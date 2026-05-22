// MySQL/MariaDB driver via mariadb-connector-c. The mariadb-connector-c API
// is ABI-compatible with libmysqlclient (it exposes mysql.h with the same
// MYSQL/MYSQL_RES/MYSQL_FIELD types and mysql_* functions), so this code
// works with either library at link time.

#include "mysql_driver.h"

#include "../../util/log.h"
#include "../../util/string_util.h"

#include <chrono>
#include <cstdlib>
#include <mysql.h>

namespace pancakes::db::drivers {

namespace {

std::string mysql_type_name(enum_field_types t) {
    switch (t) {
        case MYSQL_TYPE_TINY:        return "tinyint";
        case MYSQL_TYPE_SHORT:       return "smallint";
        case MYSQL_TYPE_LONG:        return "int";
        case MYSQL_TYPE_LONGLONG:    return "bigint";
        case MYSQL_TYPE_INT24:       return "mediumint";
        case MYSQL_TYPE_FLOAT:       return "float";
        case MYSQL_TYPE_DOUBLE:      return "double";
        case MYSQL_TYPE_DECIMAL:
        case MYSQL_TYPE_NEWDECIMAL:  return "decimal";
        case MYSQL_TYPE_TIMESTAMP:   return "timestamp";
        case MYSQL_TYPE_DATE:        return "date";
        case MYSQL_TYPE_TIME:        return "time";
        case MYSQL_TYPE_DATETIME:    return "datetime";
        case MYSQL_TYPE_YEAR:        return "year";
        case MYSQL_TYPE_VARCHAR:
        case MYSQL_TYPE_VAR_STRING:  return "varchar";
        case MYSQL_TYPE_STRING:      return "char";
        case MYSQL_TYPE_TINY_BLOB:   return "tinyblob";
        case MYSQL_TYPE_BLOB:        return "blob";
        case MYSQL_TYPE_MEDIUM_BLOB: return "mediumblob";
        case MYSQL_TYPE_LONG_BLOB:   return "longblob";
        case MYSQL_TYPE_BIT:         return "bit";
        case MYSQL_TYPE_ENUM:        return "enum";
        case MYSQL_TYPE_SET:         return "set";
        case MYSQL_TYPE_JSON:        return "json";
        case MYSQL_TYPE_GEOMETRY:    return "geometry";
        case MYSQL_TYPE_NULL:        return "null";
        default:                     return "unknown";
    }
}

ColumnType to_column_type(enum_field_types t) {
    switch (t) {
        case MYSQL_TYPE_TINY: case MYSQL_TYPE_SHORT: case MYSQL_TYPE_LONG:
        case MYSQL_TYPE_LONGLONG: case MYSQL_TYPE_INT24:
            return ColumnType::Integer;
        case MYSQL_TYPE_FLOAT: case MYSQL_TYPE_DOUBLE:
        case MYSQL_TYPE_DECIMAL: case MYSQL_TYPE_NEWDECIMAL:
            return ColumnType::Real;
        case MYSQL_TYPE_TIMESTAMP: case MYSQL_TYPE_DATETIME:
        case MYSQL_TYPE_DATE: case MYSQL_TYPE_TIME:
            return ColumnType::DateTime;
        case MYSQL_TYPE_VARCHAR: case MYSQL_TYPE_VAR_STRING:
        case MYSQL_TYPE_STRING: case MYSQL_TYPE_JSON:
        case MYSQL_TYPE_ENUM: case MYSQL_TYPE_SET:
            return ColumnType::Text;
        case MYSQL_TYPE_TINY_BLOB: case MYSQL_TYPE_BLOB:
        case MYSQL_TYPE_MEDIUM_BLOB: case MYSQL_TYPE_LONG_BLOB:
            return ColumnType::Blob;
        default: return ColumnType::Unknown;
    }
}

std::string sql_escape_literal(const std::string& s) {
    std::string out;
    for (char c : s) {
        if (c == '\'') out += "''";
        else out += c;
    }
    return out;
}

class MysqlConnection final : public Connection {
public:
    explicit MysqlConnection(MYSQL* h) : h_(h) {}
    ~MysqlConnection() override { close(); }

    bool is_open() const override { return h_ != nullptr; }
    void close() override {
        if (h_) { mysql_close(h_); h_ = nullptr; }
    }
    std::string last_error() const override {
        return h_ ? mysql_error(h_) : "(closed)";
    }

    ResultSet execute(const std::string& sql) override {
        ResultSet rs;
        if (!h_) { rs.error = "connection is closed"; return rs; }

        auto t0 = std::chrono::steady_clock::now();
        if (mysql_real_query(h_, sql.data(), (unsigned long)sql.size()) != 0) {
            rs.error = mysql_error(h_);
            return rs;
        }

        // mysql_store_result returns NULL for statements that don't produce a
        // result set (INSERT/UPDATE/DELETE/DDL); use mysql_field_count to
        // distinguish "no result expected" from "error".
        MYSQL_RES* res = mysql_store_result(h_);
        if (res == nullptr) {
            if (mysql_field_count(h_) != 0) {
                rs.error = mysql_error(h_);
                return rs;
            }
            rs.rows_affected = (int64_t)mysql_affected_rows(h_);
            rs.last_insert_id = (int64_t)mysql_insert_id(h_);
        } else {
            unsigned int ncols = mysql_num_fields(res);
            MYSQL_FIELD* fields = mysql_fetch_fields(res);
            for (unsigned int i = 0; i < ncols; ++i) {
                ColumnInfo c;
                c.name = fields[i].name ? fields[i].name : "";
                c.type_name = mysql_type_name(fields[i].type);
                c.type = to_column_type(fields[i].type);
                rs.columns.push_back(std::move(c));
            }
            MYSQL_ROW row;
            while ((row = mysql_fetch_row(res)) != nullptr) {
                unsigned long* lengths = mysql_fetch_lengths(res);
                std::vector<Cell> r;
                r.reserve(ncols);
                for (unsigned int i = 0; i < ncols; ++i) {
                    Cell cell;
                    if (!row[i]) {
                        cell.is_null = true;
                    } else {
                        cell.is_null = false;
                        cell.text.assign(row[i], lengths ? lengths[i] : 0);
                    }
                    r.push_back(std::move(cell));
                }
                rs.rows.push_back(std::move(r));
            }
            mysql_free_result(res);
        }

        auto t1 = std::chrono::steady_clock::now();
        rs.elapsed_ms = std::chrono::duration<double, std::milli>(t1 - t0).count();
        return rs;
    }

    SchemaNode load_schema(bool lazy) override {
        SchemaNode root;
        root.kind = "database";
        // Use the active database name as the root label.
        ResultSet db = execute("SELECT DATABASE()");
        if (!db.rows.empty() && !db.rows[0].empty() && !db.rows[0][0].is_null) {
            root.name = db.rows[0][0].text;
        } else {
            root.name = "(no db)";
        }

        SchemaNode tables;
        tables.kind = "folder"; tables.name = "Tables";
        for (const auto& nm : query_objects("BASE TABLE")) {
            SchemaNode t;
            t.name = nm;
            t.kind = "table";
            t.is_lazy = lazy;
            if (!lazy) t.children = load_columns(nm);
            tables.children.push_back(std::move(t));
        }

        SchemaNode views;
        views.kind = "folder"; views.name = "Views";
        for (const auto& nm : query_objects("VIEW")) {
            SchemaNode v;
            v.name = nm;
            v.kind = "view";
            v.is_lazy = lazy;
            if (!lazy) v.children = load_columns(nm);
            views.children.push_back(std::move(v));
        }

        root.children.push_back(std::move(tables));
        root.children.push_back(std::move(views));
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
        for (const auto& nm : query_objects("BASE TABLE")) {
            DiagramTable t;
            t.name = nm;
            std::string sql =
                "SELECT column_name, column_type, is_nullable, column_key "
                "FROM information_schema.columns "
                "WHERE table_schema = DATABASE() AND table_name = '" +
                sql_escape_literal(nm) + "' "
                "ORDER BY ordinal_position";
            ResultSet rs = execute(sql);
            for (const auto& row : rs.rows) {
                if (row.size() < 4) continue;
                DiagramColumn c;
                c.name = row[0].text;
                c.type = row[1].text;
                c.nullable = row[2].text == "YES";
                c.primary_key = row[3].text == "PRI";
                t.columns.push_back(std::move(c));
            }
            out.tables.push_back(std::move(t));
        }

        // Foreign keys: information_schema gives us these in a single query.
        std::string fk_sql =
            "SELECT table_name, column_name, "
            "       referenced_table_name, referenced_column_name "
            "FROM information_schema.key_column_usage "
            "WHERE table_schema = DATABASE() "
            "  AND referenced_table_name IS NOT NULL";
        ResultSet fks = execute(fk_sql);
        for (const auto& row : fks.rows) {
            if (row.size() < 4) continue;
            ForeignKey fk;
            fk.from_table  = row[0].text;
            fk.from_column = row[1].text;
            fk.to_table    = row[2].text;
            fk.to_column   = row[3].text;
            out.foreign_keys.push_back(std::move(fk));
        }
        return out;
    }

private:
    std::vector<std::string> query_objects(const std::string& kind) {
        std::vector<std::string> out;
        std::string sql =
            "SELECT table_name FROM information_schema.tables "
            "WHERE table_schema = DATABASE() AND table_type = '" +
            sql_escape_literal(kind) + "' "
            "ORDER BY table_name";
        ResultSet rs = execute(sql);
        for (const auto& row : rs.rows) {
            if (!row.empty()) out.push_back(row[0].text);
        }
        return out;
    }

    std::vector<SchemaNode> load_columns(const std::string& table) {
        std::vector<SchemaNode> out;
        std::string sql =
            "SELECT column_name, column_type, is_nullable, column_key "
            "FROM information_schema.columns "
            "WHERE table_schema = DATABASE() AND table_name = '" +
            sql_escape_literal(table) + "' "
            "ORDER BY ordinal_position";
        ResultSet rs = execute(sql);
        for (const auto& row : rs.rows) {
            if (row.size() < 4) continue;
            SchemaNode col;
            col.kind = "column";
            col.name = row[0].text;
            col.detail = row[1].text;
            if (row[2].text == "NO")  col.detail += " NOT NULL";
            if (row[3].text == "PRI") col.detail += " PK";
            out.push_back(std::move(col));
        }
        return out;
    }

    MYSQL* h_;
};

class MysqlDriver final : public Driver {
public:
    DriverKind kind() const override { return DriverKind::MySQL; }
    const char* display_name() const override { return "MySQL / MariaDB"; }

    std::unique_ptr<Connection> connect(const ConnectionProfile& p,
                                        std::string& err) override {
        MYSQL* h = mysql_init(nullptr);
        if (!h) { err = "mysql_init failed"; return nullptr; }

        // Match the Postgres driver's defaults.
        unsigned int timeout = 10;
        mysql_options(h, MYSQL_OPT_CONNECT_TIMEOUT, &timeout);
        my_bool reconnect = 1;
        mysql_options(h, MYSQL_OPT_RECONNECT, &reconnect);

        const char* host = p.host.empty() ? "localhost" : p.host.c_str();
        unsigned int port = p.port > 0 ? (unsigned int)p.port : 3306;
        const char* user = p.user.empty() ? "root" : p.user.c_str();
        const char* pass = p.password.empty() ? nullptr : p.password.c_str();
        const char* db   = p.database.empty() ? nullptr : p.database.c_str();

        if (!mysql_real_connect(h, host, user, pass, db, port,
                                 /*unix_socket=*/nullptr,
                                 CLIENT_MULTI_STATEMENTS)) {
            err = mysql_error(h);
            mysql_close(h);
            return nullptr;
        }
        return std::make_unique<MysqlConnection>(h);
    }
};

}  // namespace

void register_mysql() {
    register_driver(std::make_unique<MysqlDriver>());
}

}  // namespace pancakes::db::drivers
