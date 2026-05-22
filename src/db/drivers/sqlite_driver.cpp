#include "sqlite_driver.h"

#include "../../util/log.h"
#include "../../util/string_util.h"

#include <chrono>
#include <cstdio>
#include <cstring>
#include <sqlite3.h>

namespace pancakes::db::drivers {

namespace {

ColumnType parse_type(const std::string& decl) {
    std::string s = strings::to_upper(strings::trim(decl));
    // SQLite uses type affinity rules; we mirror them loosely.
    if (s.find("INT") != std::string::npos) return ColumnType::Integer;
    if (s.find("CHAR") != std::string::npos ||
        s.find("CLOB") != std::string::npos ||
        s.find("TEXT") != std::string::npos) return ColumnType::Text;
    if (s.find("BLOB") != std::string::npos || s.empty()) return ColumnType::Blob;
    if (s.find("REAL") != std::string::npos ||
        s.find("FLOA") != std::string::npos ||
        s.find("DOUB") != std::string::npos) return ColumnType::Real;
    if (s.find("BOOL") != std::string::npos) return ColumnType::Boolean;
    if (s.find("DATE") != std::string::npos ||
        s.find("TIME") != std::string::npos) return ColumnType::DateTime;
    return ColumnType::Unknown;
}

class SqliteConnection final : public Connection {
public:
    explicit SqliteConnection(sqlite3* db) : db_(db) {}
    ~SqliteConnection() override { close(); }

    bool is_open() const override { return db_ != nullptr; }

    void close() override {
        if (db_) {
            sqlite3_close(db_);
            db_ = nullptr;
        }
    }

    std::string last_error() const override {
        return db_ ? sqlite3_errmsg(db_) : "(closed)";
    }

    ResultSet execute(const std::string& sql) override {
        ResultSet rs;
        if (!db_) { rs.error = "connection is closed"; return rs; }

        auto t0 = std::chrono::steady_clock::now();

        sqlite3_stmt* stmt = nullptr;
        const char* tail = nullptr;
        int rc = sqlite3_prepare_v2(db_, sql.c_str(), (int)sql.size(),
                                    &stmt, &tail);
        if (rc != SQLITE_OK) {
            rs.error = sqlite3_errmsg(db_);
            if (stmt) sqlite3_finalize(stmt);
            return rs;
        }

        int col_count = sqlite3_column_count(stmt);
        for (int i = 0; i < col_count; ++i) {
            ColumnInfo c;
            const char* nm = sqlite3_column_name(stmt, i);
            c.name = nm ? nm : "";
            const char* dt = sqlite3_column_decltype(stmt, i);
            c.type_name = dt ? dt : "";
            c.type = parse_type(c.type_name);
            rs.columns.push_back(std::move(c));
        }

        for (;;) {
            rc = sqlite3_step(stmt);
            if (rc == SQLITE_ROW) {
                std::vector<Cell> row;
                row.reserve(col_count);
                for (int i = 0; i < col_count; ++i) {
                    Cell cell;
                    int t = sqlite3_column_type(stmt, i);
                    if (t == SQLITE_NULL) {
                        cell.is_null = true;
                    } else {
                        cell.is_null = false;
                        const unsigned char* txt = sqlite3_column_text(stmt, i);
                        int len = sqlite3_column_bytes(stmt, i);
                        if (txt && len > 0) {
                            cell.text.assign((const char*)txt, len);
                        }
                    }
                    row.push_back(std::move(cell));
                }
                rs.rows.push_back(std::move(row));
            } else if (rc == SQLITE_DONE) {
                break;
            } else {
                rs.error = sqlite3_errmsg(db_);
                break;
            }
        }

        rs.rows_affected = sqlite3_changes(db_);
        rs.last_insert_id = sqlite3_last_insert_rowid(db_);
        sqlite3_finalize(stmt);

        auto t1 = std::chrono::steady_clock::now();
        rs.elapsed_ms = std::chrono::duration<double, std::milli>(t1 - t0).count();
        return rs;
    }

    SchemaNode load_schema(bool lazy) override {
        SchemaNode root;
        root.kind = "database";
        root.name = "main";

        // Tables.
        SchemaNode tables;
        tables.kind = "folder";
        tables.name = "Tables";
        for (const auto& nm : query_objects("table")) {
            SchemaNode t;
            t.name = nm;
            t.kind = "table";
            t.is_lazy = lazy;
            if (!lazy) t.children = load_columns(nm);
            tables.children.push_back(std::move(t));
        }

        // Views.
        SchemaNode views;
        views.kind = "folder";
        views.name = "Views";
        for (const auto& nm : query_objects("view")) {
            SchemaNode v;
            v.name = nm;
            v.kind = "view";
            v.is_lazy = lazy;
            if (!lazy) v.children = load_columns(nm);
            views.children.push_back(std::move(v));
        }

        // Indexes.
        SchemaNode indexes;
        indexes.kind = "folder";
        indexes.name = "Indexes";
        for (const auto& nm : query_objects("index")) {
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
        // 1. Tables (and views — useful to see in the diagram even if FKs
        //    don't apply to them).
        std::vector<std::string> table_names = query_objects("table");
        for (const auto& nm : table_names) {
            DiagramTable t;
            t.name = nm;
            std::string sql = "PRAGMA table_info(\"" +
                              strings::replace_all(nm, "\"", "\"\"") + "\")";
            sqlite3_stmt* stmt = nullptr;
            if (sqlite3_prepare_v2(db_, sql.c_str(), -1, &stmt, nullptr) == SQLITE_OK) {
                while (sqlite3_step(stmt) == SQLITE_ROW) {
                    DiagramColumn c;
                    const unsigned char* cn = sqlite3_column_text(stmt, 1);
                    const unsigned char* ct = sqlite3_column_text(stmt, 2);
                    c.name = cn ? (const char*)cn : "";
                    c.type = ct ? (const char*)ct : "";
                    c.nullable = sqlite3_column_int(stmt, 3) == 0;
                    c.primary_key = sqlite3_column_int(stmt, 5) > 0;
                    t.columns.push_back(std::move(c));
                }
                sqlite3_finalize(stmt);
            }
            out.tables.push_back(std::move(t));
        }
        // 2. Foreign keys.
        for (const auto& nm : table_names) {
            std::string sql = "PRAGMA foreign_key_list(\"" +
                              strings::replace_all(nm, "\"", "\"\"") + "\")";
            sqlite3_stmt* stmt = nullptr;
            if (sqlite3_prepare_v2(db_, sql.c_str(), -1, &stmt, nullptr) != SQLITE_OK)
                continue;
            while (sqlite3_step(stmt) == SQLITE_ROW) {
                // Columns of foreign_key_list:
                //   0:id 1:seq 2:table 3:from 4:to 5:on_update 6:on_delete 7:match
                ForeignKey fk;
                fk.from_table  = nm;
                const unsigned char* tt = sqlite3_column_text(stmt, 2);
                const unsigned char* ff = sqlite3_column_text(stmt, 3);
                const unsigned char* tc = sqlite3_column_text(stmt, 4);
                fk.to_table    = tt ? (const char*)tt : "";
                fk.from_column = ff ? (const char*)ff : "";
                fk.to_column   = tc ? (const char*)tc : "";
                out.foreign_keys.push_back(std::move(fk));
            }
            sqlite3_finalize(stmt);
        }
        return out;
    }

private:
    std::vector<std::string> query_objects(const std::string& kind) {
        std::vector<std::string> out;
        std::string sql =
            "SELECT name FROM sqlite_master WHERE type=? "
            "AND name NOT LIKE 'sqlite_%' ORDER BY name";
        sqlite3_stmt* stmt = nullptr;
        if (sqlite3_prepare_v2(db_, sql.c_str(), -1, &stmt, nullptr) != SQLITE_OK) {
            return out;
        }
        sqlite3_bind_text(stmt, 1, kind.c_str(), -1, SQLITE_STATIC);
        while (sqlite3_step(stmt) == SQLITE_ROW) {
            const unsigned char* nm = sqlite3_column_text(stmt, 0);
            if (nm) out.emplace_back((const char*)nm);
        }
        sqlite3_finalize(stmt);
        return out;
    }

    std::vector<SchemaNode> load_columns(const std::string& table) {
        std::vector<SchemaNode> out;
        std::string sql = "PRAGMA table_info(\"" +
                          strings::replace_all(table, "\"", "\"\"") + "\")";
        sqlite3_stmt* stmt = nullptr;
        if (sqlite3_prepare_v2(db_, sql.c_str(), -1, &stmt, nullptr) != SQLITE_OK) {
            return out;
        }
        while (sqlite3_step(stmt) == SQLITE_ROW) {
            SchemaNode col;
            col.kind = "column";
            const unsigned char* nm = sqlite3_column_text(stmt, 1);
            const unsigned char* tp = sqlite3_column_text(stmt, 2);
            int notnull = sqlite3_column_int(stmt, 3);
            int pk = sqlite3_column_int(stmt, 5);
            col.name = nm ? (const char*)nm : "";
            col.detail = tp ? (const char*)tp : "";
            if (pk) col.detail += " PK";
            if (notnull) col.detail += " NOT NULL";
            out.push_back(std::move(col));
        }
        sqlite3_finalize(stmt);
        return out;
    }

    sqlite3* db_;
};

class SqliteDriver final : public Driver {
public:
    DriverKind kind() const override { return DriverKind::SQLite; }
    const char* display_name() const override { return "SQLite"; }
    std::unique_ptr<Connection> connect(const ConnectionProfile& p,
                                        std::string& err) override {
        // SQLite would silently open a private temp DB for an empty path or
        // create a new file on any writable directory. Both look like
        // "success" to the user even when they meant to point at a real
        // database, so we apply some sanity checks first.
        std::string path = strings::trim(p.database);
        if (path.empty()) {
            err = "Database file path is required";
            return nullptr;
        }
        // Allow ":memory:" and "file:" URIs — those are intentional.
        bool is_special = path == ":memory:" ||
                          strings::starts_with(path, "file:");
        if (!is_special) {
            // The file should exist already; we don't auto-create from the
            // connect dialog, since silent creation tends to surprise users
            // who have a typo.
            FILE* f = std::fopen(path.c_str(), "rb");
            if (!f) {
                err = "File not found: " + path;
                return nullptr;
            }
            std::fclose(f);
        }

        sqlite3* db = nullptr;
        int flags = SQLITE_OPEN_READWRITE;
        if (is_special) flags |= SQLITE_OPEN_CREATE | SQLITE_OPEN_URI;
        int rc = sqlite3_open_v2(path.c_str(), &db, flags, nullptr);
        if (rc != SQLITE_OK) {
            err = db ? sqlite3_errmsg(db) : "open failed";
            if (db) sqlite3_close(db);
            return nullptr;
        }
        // Validate the file is actually a SQLite database by running a cheap
        // pragma. A non-DB file (or wrong format) errors here.
        char* errmsg = nullptr;
        rc = sqlite3_exec(db, "PRAGMA schema_version;", nullptr, nullptr, &errmsg);
        if (rc != SQLITE_OK) {
            err = errmsg ? errmsg : "not a valid SQLite database";
            if (errmsg) sqlite3_free(errmsg);
            sqlite3_close(db);
            return nullptr;
        }
        return std::make_unique<SqliteConnection>(db);
    }
};

}  // namespace

void register_sqlite() {
    register_driver(std::make_unique<SqliteDriver>());
}

}  // namespace pancakes::db::drivers
