// DuckDB driver. DuckDB is embedded — there's no server — so the connection
// is just a handle on a local database file (or `:memory:`).
//
// The headline reason for this driver is its built-in Parquet/Delta/Iceberg
// readers. When a connection profile has `options["attach_<format>"]` set,
// the driver loads the matching extension and auto-creates a view per path
// so the schema tree shows the lakehouse table as if it were a real table.

#include "duckdb_driver.h"

#include "../../util/log.h"
#include "../../util/string_util.h"

#include <chrono>
#include <duckdb.h>
#include <filesystem>

namespace pancakes::db::drivers {

namespace fs = std::filesystem;

namespace {

std::string sql_escape_literal(const std::string& s) {
    std::string out;
    for (char c : s) {
        if (c == '\'') out += "''";
        else out += c;
    }
    return out;
}

std::string sql_escape_ident(const std::string& s) {
    std::string out = "\"";
    for (char c : s) {
        if (c == '"') out += "\"\"";
        else out += c;
    }
    out += "\"";
    return out;
}

// Best-effort: turn a filesystem path into a friendly view name.
std::string duckdb_type_name(duckdb_type t) {
    switch (t) {
        case DUCKDB_TYPE_BOOLEAN:      return "boolean";
        case DUCKDB_TYPE_TINYINT:      return "tinyint";
        case DUCKDB_TYPE_SMALLINT:     return "smallint";
        case DUCKDB_TYPE_INTEGER:      return "integer";
        case DUCKDB_TYPE_BIGINT:       return "bigint";
        case DUCKDB_TYPE_HUGEINT:      return "hugeint";
        case DUCKDB_TYPE_UTINYINT:     return "utinyint";
        case DUCKDB_TYPE_USMALLINT:    return "usmallint";
        case DUCKDB_TYPE_UINTEGER:     return "uinteger";
        case DUCKDB_TYPE_UBIGINT:      return "ubigint";
        case DUCKDB_TYPE_FLOAT:        return "float";
        case DUCKDB_TYPE_DOUBLE:       return "double";
        case DUCKDB_TYPE_DECIMAL:      return "decimal";
        case DUCKDB_TYPE_DATE:         return "date";
        case DUCKDB_TYPE_TIME:         return "time";
        case DUCKDB_TYPE_TIMESTAMP:    return "timestamp";
        case DUCKDB_TYPE_TIMESTAMP_S:  return "timestamp_s";
        case DUCKDB_TYPE_TIMESTAMP_MS: return "timestamp_ms";
        case DUCKDB_TYPE_TIMESTAMP_NS: return "timestamp_ns";
        case DUCKDB_TYPE_TIMESTAMP_TZ: return "timestamptz";
        case DUCKDB_TYPE_INTERVAL:     return "interval";
        case DUCKDB_TYPE_VARCHAR:      return "varchar";
        case DUCKDB_TYPE_BLOB:         return "blob";
        case DUCKDB_TYPE_UUID:         return "uuid";
        case DUCKDB_TYPE_ENUM:         return "enum";
        case DUCKDB_TYPE_LIST:         return "list";
        case DUCKDB_TYPE_STRUCT:       return "struct";
        case DUCKDB_TYPE_MAP:          return "map";
        case DUCKDB_TYPE_ARRAY:        return "array";
        case DUCKDB_TYPE_BIT:          return "bit";
        case DUCKDB_TYPE_UNION:        return "union";
        default:                       return "unknown";
    }
}

std::string view_name_for(const std::string& path) {
    fs::path p(path);
    std::string n = p.filename().string();
    if (n.empty()) n = p.parent_path().filename().string();
    if (n.empty()) n = "data";
    // Drop common extensions.
    for (const std::string& ext : {".parquet", ".pq", ".delta"}) {
        if (n.size() > ext.size() &&
            n.compare(n.size() - ext.size(), ext.size(), ext) == 0) {
            n.erase(n.size() - ext.size());
            break;
        }
    }
    // Replace anything non-alnum with underscores so it works without quoting.
    for (char& c : n) {
        if (!std::isalnum((unsigned char)c) && c != '_') c = '_';
    }
    if (n.empty() || std::isdigit((unsigned char)n[0])) n = "t_" + n;
    return n;
}

class DuckdbConnection final : public Connection {
public:
    DuckdbConnection(duckdb_database db, duckdb_connection conn)
        : db_(db), conn_(conn) {}
    ~DuckdbConnection() override { close(); }

    bool is_open() const override { return conn_ != nullptr; }
    void close() override {
        if (conn_) { duckdb_disconnect(&conn_); conn_ = nullptr; }
        if (db_)   { duckdb_close(&db_);        db_   = nullptr; }
    }
    std::string last_error() const override {
        // DuckDB stores per-result errors; per-connection there's nothing
        // analogous, so we keep a copy of the last execute() error.
        return last_error_;
    }

    ResultSet execute(const std::string& sql) override {
        ResultSet rs;
        if (!conn_) { rs.error = "connection is closed"; return rs; }

        auto t0 = std::chrono::steady_clock::now();
        duckdb_result res;
        duckdb_state state = duckdb_query(conn_, sql.c_str(), &res);
        if (state == DuckDBError) {
            const char* msg = duckdb_result_error(&res);
            rs.error = msg ? msg : "duckdb error";
            last_error_ = rs.error;
            duckdb_destroy_result(&res);
            return rs;
        }

        idx_t ncols = duckdb_column_count(&res);
        for (idx_t i = 0; i < ncols; ++i) {
            ColumnInfo c;
            const char* nm = duckdb_column_name(&res, i);
            c.name = nm ? nm : "";
            c.type_name = duckdb_type_name(duckdb_column_type(&res, i));
            // Map a few common ones onto our enum; the rest stay Unknown
            // (the type_name string is what the UI displays).
            duckdb_type t = duckdb_column_type(&res, i);
            switch (t) {
                case DUCKDB_TYPE_BOOLEAN: c.type = ColumnType::Boolean; break;
                case DUCKDB_TYPE_TINYINT: case DUCKDB_TYPE_SMALLINT:
                case DUCKDB_TYPE_INTEGER: case DUCKDB_TYPE_BIGINT:
                case DUCKDB_TYPE_HUGEINT: case DUCKDB_TYPE_UTINYINT:
                case DUCKDB_TYPE_USMALLINT: case DUCKDB_TYPE_UINTEGER:
                case DUCKDB_TYPE_UBIGINT:
                    c.type = ColumnType::Integer; break;
                case DUCKDB_TYPE_FLOAT: case DUCKDB_TYPE_DOUBLE:
                case DUCKDB_TYPE_DECIMAL:
                    c.type = ColumnType::Real; break;
                case DUCKDB_TYPE_VARCHAR: case DUCKDB_TYPE_UUID:
                case DUCKDB_TYPE_ENUM:
                    c.type = ColumnType::Text; break;
                case DUCKDB_TYPE_BLOB:
                    c.type = ColumnType::Blob; break;
                case DUCKDB_TYPE_DATE: case DUCKDB_TYPE_TIME:
                case DUCKDB_TYPE_TIMESTAMP: case DUCKDB_TYPE_TIMESTAMP_S:
                case DUCKDB_TYPE_TIMESTAMP_MS: case DUCKDB_TYPE_TIMESTAMP_NS:
                case DUCKDB_TYPE_TIMESTAMP_TZ:
                    c.type = ColumnType::DateTime; break;
                default:
                    c.type = ColumnType::Unknown;
            }
            rs.columns.push_back(std::move(c));
        }

        idx_t nrows = duckdb_row_count(&res);
        for (idx_t r = 0; r < nrows; ++r) {
            std::vector<Cell> row;
            row.reserve(ncols);
            for (idx_t c = 0; c < ncols; ++c) {
                Cell cell;
                if (duckdb_value_is_null(&res, c, r)) {
                    cell.is_null = true;
                } else {
                    char* v = duckdb_value_varchar(&res, c, r);
                    cell.is_null = false;
                    if (v) {
                        cell.text = v;
                        duckdb_free(v);
                    }
                }
                row.push_back(std::move(cell));
            }
            rs.rows.push_back(std::move(row));
        }
        rs.rows_affected = (int64_t)duckdb_rows_changed(&res);
        duckdb_destroy_result(&res);

        auto t1 = std::chrono::steady_clock::now();
        rs.elapsed_ms = std::chrono::duration<double, std::milli>(t1 - t0).count();
        return rs;
    }

    SchemaNode load_schema(bool lazy) override {
        SchemaNode root;
        root.kind = "database";
        root.name = "duckdb";

        SchemaNode tables;
        tables.kind = "folder"; tables.name = "Tables";
        for (const auto& nm : query_relations("BASE TABLE")) {
            SchemaNode t;
            t.name = nm;
            t.kind = "table";
            t.is_lazy = lazy;
            if (!lazy) t.children = load_columns(nm);
            tables.children.push_back(std::move(t));
        }

        SchemaNode views;
        views.kind = "folder"; views.name = "Views";
        for (const auto& nm : query_relations("VIEW")) {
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

private:
    std::vector<std::string> query_relations(const std::string& kind) {
        std::vector<std::string> out;
        std::string sql =
            "SELECT table_name FROM information_schema.tables "
            "WHERE table_schema = 'main' AND table_type = '" +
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
            "SELECT column_name, data_type, is_nullable "
            "FROM information_schema.columns "
            "WHERE table_schema = 'main' AND table_name = '" +
            sql_escape_literal(table) + "' "
            "ORDER BY ordinal_position";
        ResultSet rs = execute(sql);
        for (const auto& row : rs.rows) {
            if (row.size() < 3) continue;
            SchemaNode col;
            col.kind = "column";
            col.name = row[0].text;
            col.detail = row[1].text;
            if (row[2].text == "NO") col.detail += " NOT NULL";
            out.push_back(std::move(col));
        }
        return out;
    }

    duckdb_database db_ = nullptr;
    duckdb_connection conn_ = nullptr;
    std::string last_error_;
};

class DuckdbDriver final : public Driver {
public:
    DriverKind kind() const override { return DriverKind::DuckDB; }
    const char* display_name() const override { return "DuckDB"; }

    std::unique_ptr<Connection> connect(const ConnectionProfile& p,
                                        std::string& err) override {
        const char* path = (p.database.empty() || p.database == ":memory:")
                              ? nullptr
                              : p.database.c_str();
        duckdb_database db = nullptr;
        if (duckdb_open(path, &db) == DuckDBError) {
            err = "duckdb_open failed";
            return nullptr;
        }
        duckdb_connection conn = nullptr;
        if (duckdb_connect(db, &conn) == DuckDBError) {
            err = "duckdb_connect failed";
            duckdb_close(&db);
            return nullptr;
        }
        auto c = std::make_unique<DuckdbConnection>(db, conn);

        // Honor any "attach_<format>" options by loading the extension and
        // creating a view per path. We do this here rather than in the
        // generic execute path so a freshly-opened lakehouse connection
        // already shows tables in the schema tree.
        auto run = [&](const std::string& sql) {
            return c->execute(sql);
        };

        auto attach_each = [&](const std::string& key,
                               const std::string& install,
                               const std::string& fn,
                               const std::string& glob_suffix) {
            auto it = p.options.find(key);
            if (it == p.options.end() || it->second.empty()) return;
            // INSTALL returns an error if already installed and offline; we
            // ignore the error and rely on LOAD to surface a real problem.
            (void)run("INSTALL " + install + ";");
            ResultSet load = run("LOAD " + install + ";");
            if (!load.error.empty()) {
                err = "DuckDB couldn't load `" + install +
                      "` extension: " + load.error;
            }
            // Multiple paths separated by semicolons.
            std::string paths = it->second;
            size_t start = 0;
            while (start < paths.size()) {
                size_t end = paths.find(';', start);
                std::string path = paths.substr(
                    start, end == std::string::npos ? std::string::npos : end - start);
                while (!path.empty() && path.back() == ' ') path.pop_back();
                while (!path.empty() && path.front() == ' ') path.erase(0, 1);
                if (!path.empty()) {
                    std::string view = view_name_for(path);
                    std::string arg = path;
                    if (!glob_suffix.empty()) arg += glob_suffix;
                    std::string sql =
                        "CREATE OR REPLACE VIEW " +
                        sql_escape_ident(view) + " AS SELECT * FROM " +
                        fn + "('" + sql_escape_literal(arg) + "');";
                    ResultSet rs = run(sql);
                    if (!rs.error.empty()) {
                        err = "Couldn't attach " + path + ": " + rs.error;
                    }
                }
                if (end == std::string::npos) break;
                start = end + 1;
            }
        };

        // Parquet is built-in; INSTALL is a no-op and LOAD is implicit. We
        // still pass it through `attach_each` for symmetry but with an empty
        // extension name handled below.
        auto it = p.options.find("attach_parquet");
        if (it != p.options.end() && !it->second.empty()) {
            std::string paths = it->second;
            size_t start = 0;
            while (start < paths.size()) {
                size_t end = paths.find(';', start);
                std::string path = paths.substr(
                    start, end == std::string::npos ? std::string::npos : end - start);
                while (!path.empty() && path.back() == ' ') path.pop_back();
                while (!path.empty() && path.front() == ' ') path.erase(0, 1);
                if (!path.empty()) {
                    // If the path is a directory, glob the parquet files
                    // inside; if it's a single file, use it directly.
                    std::error_code ec;
                    std::string arg = path;
                    if (fs::is_directory(path, ec)) arg = path + "/*.parquet";
                    std::string view = view_name_for(path);
                    std::string sql =
                        "CREATE OR REPLACE VIEW " +
                        sql_escape_ident(view) +
                        " AS SELECT * FROM read_parquet('" +
                        sql_escape_literal(arg) + "');";
                    ResultSet rs = c->execute(sql);
                    if (!rs.error.empty()) {
                        err = "Couldn't attach parquet " + path +
                              ": " + rs.error;
                    }
                }
                if (end == std::string::npos) break;
                start = end + 1;
            }
        }
        attach_each("attach_delta",   "delta",   "delta_scan",   "");
        attach_each("attach_iceberg", "iceberg", "iceberg_scan", "");

        return c;
    }
};

}  // namespace

void register_duckdb() {
    register_driver(std::make_unique<DuckdbDriver>());
}

}  // namespace pancakes::db::drivers
