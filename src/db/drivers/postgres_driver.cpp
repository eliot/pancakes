// PostgreSQL driver implemented against libpq. Connections are made via
// PQconnectdb; queries via PQexec. We intentionally keep the surface small
// (single-statement execute, no streaming) to mirror the SQLite driver.

#include "postgres_driver.h"

#include "../../util/log.h"
#include "../../util/string_util.h"

#include <chrono>
#include <cstdlib>
#include <libpq-fe.h>

namespace pancakes::db::drivers {

namespace {

// Map a small set of common Postgres OIDs to their canonical type names.
// For anything else we just return the OID number as text — the UI doesn't
// rely on this for correctness, only display.
std::string pg_type_name(unsigned int oid) {
    switch (oid) {
        case 16:    return "bool";
        case 17:    return "bytea";
        case 18:    return "char";
        case 20:    return "int8";
        case 21:    return "int2";
        case 23:    return "int4";
        case 25:    return "text";
        case 114:   return "json";
        case 700:   return "float4";
        case 701:   return "float8";
        case 1042:  return "char";
        case 1043:  return "varchar";
        case 1082:  return "date";
        case 1083:  return "time";
        case 1114:  return "timestamp";
        case 1184:  return "timestamptz";
        case 1186:  return "interval";
        case 1700:  return "numeric";
        case 2950:  return "uuid";
        case 3802:  return "jsonb";
        default:    return std::to_string(oid);
    }
}

ColumnType to_column_type(unsigned int oid) {
    switch (oid) {
        case 16:    return ColumnType::Boolean;
        case 20: case 21: case 23:                   return ColumnType::Integer;
        case 700: case 701: case 1700:               return ColumnType::Real;
        case 25: case 18: case 1042: case 1043: case 2950:
        case 114: case 3802:                         return ColumnType::Text;
        case 17:                                     return ColumnType::Blob;
        case 1082: case 1083: case 1114: case 1184:  return ColumnType::DateTime;
        default:                                     return ColumnType::Unknown;
    }
}

// Single-quote escape for in-line SQL literals (we use parameterized queries
// where it matters, but a few PRAGMA-equivalent catalog queries embed the
// table name).
std::string sql_escape(const std::string& s) {
    std::string out;
    out.reserve(s.size());
    for (char c : s) {
        if (c == '\'') out += "''";
        else out += c;
    }
    return out;
}

class PostgresConnection final : public Connection {
public:
    explicit PostgresConnection(PGconn* c) : conn_(c) {}
    ~PostgresConnection() override { close(); }

    bool is_open() const override {
        return conn_ && PQstatus(conn_) == CONNECTION_OK;
    }
    void close() override {
        if (conn_) { PQfinish(conn_); conn_ = nullptr; }
    }
    std::string last_error() const override {
        return conn_ ? PQerrorMessage(conn_) : "(closed)";
    }

    ResultSet execute(const std::string& sql) override {
        ResultSet rs;
        if (!is_open()) { rs.error = "connection is closed"; return rs; }

        auto t0 = std::chrono::steady_clock::now();
        PGresult* res = PQexec(conn_, sql.c_str());
        ExecStatusType st = PQresultStatus(res);

        if (st == PGRES_BAD_RESPONSE || st == PGRES_FATAL_ERROR ||
            st == PGRES_NONFATAL_ERROR || st == PGRES_PIPELINE_ABORTED) {
            rs.error = PQresultErrorMessage(res);
            // Trim trailing newline from libpq messages.
            while (!rs.error.empty() && (rs.error.back() == '\n' ||
                                          rs.error.back() == '\r')) {
                rs.error.pop_back();
            }
            PQclear(res);
            return rs;
        }

        if (st == PGRES_TUPLES_OK || st == PGRES_SINGLE_TUPLE) {
            int ncols = PQnfields(res);
            for (int i = 0; i < ncols; ++i) {
                ColumnInfo c;
                const char* nm = PQfname(res, i);
                c.name = nm ? nm : "";
                c.type_name = pg_type_name(PQftype(res, i));
                c.type = to_column_type(PQftype(res, i));
                rs.columns.push_back(std::move(c));
            }
            int nrows = PQntuples(res);
            for (int r = 0; r < nrows; ++r) {
                std::vector<Cell> row;
                row.reserve(ncols);
                for (int c = 0; c < ncols; ++c) {
                    Cell cell;
                    if (PQgetisnull(res, r, c)) {
                        cell.is_null = true;
                    } else {
                        cell.is_null = false;
                        const char* v = PQgetvalue(res, r, c);
                        int len = PQgetlength(res, r, c);
                        if (v && len > 0) cell.text.assign(v, len);
                    }
                    row.push_back(std::move(cell));
                }
                rs.rows.push_back(std::move(row));
            }
        } else if (st == PGRES_COMMAND_OK) {
            const char* cmd = PQcmdTuples(res);
            if (cmd && *cmd) rs.rows_affected = std::atoll(cmd);
        }

        PQclear(res);
        auto t1 = std::chrono::steady_clock::now();
        rs.elapsed_ms = std::chrono::duration<double, std::milli>(t1 - t0).count();
        return rs;
    }

    SchemaNode load_schema(bool lazy) override {
        SchemaNode root;
        root.kind = "database";
        // Show the active dbname as the root label.
        const char* db = PQdb(conn_);
        root.name = db ? db : "postgres";

        SchemaNode tables;
        tables.kind = "folder";
        tables.name = "Tables";
        for (const auto& nm : query_relations("'r'")) {
            SchemaNode t;
            t.name = nm;
            t.kind = "table";
            t.is_lazy = lazy;
            if (!lazy) t.children = load_columns(nm);
            tables.children.push_back(std::move(t));
        }

        SchemaNode views;
        views.kind = "folder";
        views.name = "Views";
        for (const auto& nm : query_relations("'v','m'")) {
            SchemaNode v;
            v.name = nm;
            v.kind = "view";
            v.is_lazy = lazy;
            if (!lazy) v.children = load_columns(nm);
            views.children.push_back(std::move(v));
        }

        SchemaNode indexes;
        indexes.kind = "folder";
        indexes.name = "Indexes";
        for (const auto& nm : query_relations("'i'")) {
            SchemaNode idx;
            idx.name = nm;
            idx.kind = "index";
            indexes.children.push_back(std::move(idx));
        }

        root.children.push_back(std::move(tables));
        root.children.push_back(std::move(views));
        root.children.push_back(std::move(indexes));
        return root;
    }

    std::vector<SchemaNode> expand_schema_node(const SchemaNode& node) override {
        if (node.kind == "table" || node.kind == "view") {
            return load_columns(node.name);
        }
        return {};
    }

    DiagramData load_diagram() override {
        DiagramData out;

        // Tables and their columns (with PK / nullability).
        std::vector<std::string> tnames = query_relations("'r'");
        for (const auto& nm : tnames) {
            DiagramTable t;
            t.name = nm;
            std::string sql =
                "SELECT a.attname, format_type(a.atttypid, a.atttypmod), "
                "       a.attnotnull, "
                "       COALESCE(p.is_pk, false) "
                "FROM pg_attribute a "
                "LEFT JOIN ( "
                "  SELECT unnest(i.indkey) AS attnum, true AS is_pk, i.indrelid "
                "  FROM pg_index i WHERE i.indisprimary "
                ") p ON p.indrelid = a.attrelid AND p.attnum = a.attnum "
                "WHERE a.attrelid = '" + sql_escape(nm) + "'::regclass "
                "  AND a.attnum > 0 AND NOT a.attisdropped "
                "ORDER BY a.attnum";
            ResultSet rs = execute(sql);
            for (const auto& row : rs.rows) {
                if (row.size() < 4) continue;
                DiagramColumn c;
                c.name = row[0].text;
                c.type = row[1].text;
                c.nullable = row[2].text != "t";
                c.primary_key = row[3].text == "t";
                t.columns.push_back(std::move(c));
            }
            out.tables.push_back(std::move(t));
        }

        // Foreign keys (single-column FKs only — multi-column ones are
        // approximated by their first column to keep the diagram readable).
        std::string fk_sql =
            "SELECT cl.relname, att.attname, fcl.relname, fatt.attname "
            "FROM pg_constraint c "
            "JOIN pg_class cl  ON cl.oid  = c.conrelid "
            "JOIN pg_class fcl ON fcl.oid = c.confrelid "
            "JOIN pg_attribute att  ON att.attrelid  = c.conrelid "
            "                     AND att.attnum    = c.conkey[1] "
            "JOIN pg_attribute fatt ON fatt.attrelid = c.confrelid "
            "                     AND fatt.attnum   = c.confkey[1] "
            "WHERE c.contype = 'f' "
            "  AND cl.relnamespace = 'public'::regnamespace";
        ResultSet fks = execute(fk_sql);
        for (const auto& row : fks.rows) {
            if (row.size() < 4) continue;
            ForeignKey fk;
            fk.from_table = row[0].text;
            fk.from_column = row[1].text;
            fk.to_table = row[2].text;
            fk.to_column = row[3].text;
            out.foreign_keys.push_back(std::move(fk));
        }
        return out;
    }

private:
    std::vector<std::string> query_relations(const std::string& kinds) {
        std::vector<std::string> out;
        std::string sql =
            "SELECT relname FROM pg_class "
            "WHERE relkind IN (" + kinds + ") "
            "  AND relnamespace = 'public'::regnamespace "
            "ORDER BY relname";
        ResultSet rs = execute(sql);
        for (const auto& row : rs.rows) {
            if (!row.empty()) out.push_back(row[0].text);
        }
        return out;
    }

    std::vector<SchemaNode> load_columns(const std::string& table) {
        std::vector<SchemaNode> out;
        std::string sql =
            "SELECT a.attname, format_type(a.atttypid, a.atttypmod), "
            "       a.attnotnull "
            "FROM pg_attribute a "
            "WHERE a.attrelid = '" + sql_escape(table) + "'::regclass "
            "  AND a.attnum > 0 AND NOT a.attisdropped "
            "ORDER BY a.attnum";
        ResultSet rs = execute(sql);
        for (const auto& row : rs.rows) {
            if (row.size() < 3) continue;
            SchemaNode col;
            col.kind = "column";
            col.name = row[0].text;
            col.detail = row[1].text;
            if (row[2].text == "t") col.detail += " NOT NULL";
            out.push_back(std::move(col));
        }
        return out;
    }

    PGconn* conn_;
};

class PostgresDriver final : public Driver {
public:
    DriverKind kind() const override { return DriverKind::Postgres; }
    const char* display_name() const override { return "PostgreSQL"; }

    std::unique_ptr<Connection> connect(const ConnectionProfile& p,
                                        std::string& err) override {
        // Build a libpq conninfo string. We always set application_name so
        // queries from Pancakes are visible in pg_stat_activity.
        std::string conninfo;
        auto add = [&](const std::string& k, const std::string& v) {
            if (v.empty()) return;
            if (!conninfo.empty()) conninfo += " ";
            std::string esc;
            esc.reserve(v.size() + 2);
            for (char c : v) {
                if (c == '\\' || c == '\'') esc.push_back('\\');
                esc.push_back(c);
            }
            conninfo += k + "='" + esc + "'";
        };
        add("host", p.host.empty() ? "localhost" : p.host);
        add("port", p.port > 0 ? std::to_string(p.port) : "5432");
        if (!p.database.empty()) add("dbname", p.database);
        if (!p.user.empty())     add("user", p.user);
        if (!p.password.empty()) add("password", p.password);
        add("application_name", "Pancakes");
        add("connect_timeout", "10");

        PGconn* conn = PQconnectdb(conninfo.c_str());
        if (PQstatus(conn) != CONNECTION_OK) {
            err = PQerrorMessage(conn);
            while (!err.empty() && (err.back() == '\n' || err.back() == '\r')) {
                err.pop_back();
            }
            PQfinish(conn);
            return nullptr;
        }
        return std::make_unique<PostgresConnection>(conn);
    }
};

}  // namespace

void register_postgres() {
    register_driver(std::make_unique<PostgresDriver>());
}

}  // namespace pancakes::db::drivers
