// C ABI implementation. Wraps the C++ core types behind a stable C surface.

#include "include/pancakes_c.h"

#include "../db/connection_manager.h"
#include "../db/database.h"
#include "../db/drivers/sqlite_driver.h"
#include "../util/json.h"
#include "../util/log.h"
#include "../util/paths.h"

#if PANCAKES_HAS_SQLITE
#include <sqlite3.h>
#endif

#if PANCAKES_HAS_POSTGRES
#include "../db/drivers/postgres_driver.h"
#include "../services/local_pg.h"
#endif

#if PANCAKES_HAS_MYSQL
#include "../db/drivers/mysql_driver.h"
#endif

#if PANCAKES_HAS_DUCKDB
#include "../db/drivers/duckdb_driver.h"
#endif

#include "../services/local_mysql.h"
#include "../services/local_valkey.h"
#include "../services/local_mongo.h"
#include "../services/local_cassandra.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <memory>
#include <mutex>
#include <pwd.h>
#include <random>
#include <string>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>

using namespace pancakes;

namespace {

std::once_flag g_init_flag;
std::unique_ptr<db::ConnectionManager> g_manager;

thread_local std::string tl_error;

void set_error(std::string s) { tl_error = std::move(s); }

char* dup_str(const std::string& s) {
    char* out = (char*)std::malloc(s.size() + 1);
    if (!out) return nullptr;
    std::memcpy(out, s.data(), s.size());
    out[s.size()] = '\0';
    return out;
}

std::string default_data_dir() {
#ifdef __APPLE__
    const char* home = std::getenv("HOME");
    if (!home || !*home) {
        struct passwd* pw = getpwuid(getuid());
        home = pw ? pw->pw_dir : "/tmp";
    }
    std::string base = std::string(home) + "/Library/Application Support";
    std::string dir = base + "/Pancakes";
#else
    const char* xdg = std::getenv("XDG_DATA_HOME");
    std::string base;
    if (xdg && *xdg) {
        base = xdg;
    } else {
        const char* home = std::getenv("HOME");
        if (!home) {
            struct passwd* pw = getpwuid(getuid());
            home = pw ? pw->pw_dir : "/tmp";
        }
        base = std::string(home) + "/.local/share";
    }
    std::string dir = base + "/pancakes";
#endif
    paths::ensure_dir(base);
    paths::ensure_dir(dir);
    return dir;
}

std::string default_config_path_impl() {
    return paths::join(default_data_dir(), "connections.json");
}

std::string queries_file_path() {
    return paths::join(default_data_dir(), "queries.json");
}

std::string make_random_id() {
    static std::mt19937_64 rng{
        static_cast<uint64_t>(
            std::chrono::steady_clock::now().time_since_epoch().count())};
    char buf[33];
    std::snprintf(buf, sizeof(buf), "%016llx%016llx",
                  (unsigned long long)rng(), (unsigned long long)rng());
    return std::string(buf, 32);
}

std::string utc_now_iso8601() {
    std::time_t t = std::time(nullptr);
    std::tm tm{};
    gmtime_r(&t, &tm);
    char buf[32];
    std::strftime(buf, sizeof(buf), "%Y-%m-%dT%H:%M:%SZ", &tm);
    return buf;
}

json::Value load_queries_array() {
    std::string raw;
    if (!paths::read_file(queries_file_path(), raw)) {
        return json::Value::make_array();
    }
    json::Value v;
    std::string err;
    if (!json::decode(raw, v, &err) || !v.is_array()) {
        return json::Value::make_array();
    }
    return v;
}

bool save_queries_array(const json::Value& arr) {
    return paths::write_file(queries_file_path(), json::encode(arr, true));
}

json::Value profile_to_json(const db::ConnectionProfile& p) {
    json::Value v = json::Value::make_object();
    v["id"]       = p.id;
    v["name"]     = p.name;
    v["driver"]   = std::string(db::driver_kind_name(p.driver));
    v["host"]     = p.host;
    v["port"]     = p.port;
    v["database"] = p.database;
    v["user"]     = p.user;
    v["password"] = p.password;
    json::Value opts = json::Value::make_object();
    for (const auto& [k, val] : p.options) opts[k] = val;
    v["options"] = opts;
    return v;
}

db::ConnectionProfile profile_from_json(const json::Value& v) {
    db::ConnectionProfile p;
    p.id       = v.at("id").as_string();
    p.name     = v.at("name").as_string();
    p.driver   = db::driver_kind_from_name(v.at("driver").as_string());
    p.host     = v.at("host").as_string();
    p.port     = v.at("port").as_int();
    p.database = v.at("database").as_string();
    p.user     = v.at("user").as_string();
    p.password = v.at("password").as_string();
    if (v.has("options") && v.at("options").is_object()) {
        for (const auto& [k, val] : v.at("options").object()) {
            p.options[k] = val.as_string();
        }
    }
    return p;
}

json::Value schema_to_json(const db::SchemaNode& n) {
    json::Value v = json::Value::make_object();
    v["name"] = n.name;
    v["kind"] = n.kind;
    if (!n.detail.empty()) v["detail"] = n.detail;
    if (n.is_lazy) v["lazy"] = true;
    if (!n.children.empty()) {
        json::Value arr = json::Value::make_array();
        for (const auto& c : n.children) arr.push_back(schema_to_json(c));
        v["children"] = arr;
    }
    return v;
}

}  // namespace

// =============================================================================
// Lifecycle
// =============================================================================

extern "C" void pc_init(const char* config_path) {
    std::call_once(g_init_flag, [&]() {
#if PANCAKES_HAS_SQLITE
        db::drivers::register_sqlite();
#endif
#if PANCAKES_HAS_POSTGRES
        db::drivers::register_postgres();
#endif
#if PANCAKES_HAS_MYSQL
        db::drivers::register_mysql();
#endif
#if PANCAKES_HAS_DUCKDB
        db::drivers::register_duckdb();
#endif
    });
    std::string path = config_path && *config_path ? config_path
                                                   : default_config_path_impl();
    g_manager = std::make_unique<db::ConnectionManager>(path);
    g_manager->load();
    PLOG_INFO("Pancakes core initialized: ", path);
}

extern "C" char* pc_default_config_path(void) {
    return dup_str(default_config_path_impl());
}

extern "C" char* pc_databases_dir(void) {
    std::string dir = paths::join(default_data_dir(), "databases");
    paths::ensure_dir(dir);
    return dup_str(dir);
}

extern "C" const char* pc_last_error(void) {
    return tl_error.c_str();
}

extern "C" void pc_free_string(char* s) {
    std::free(s);
}

// =============================================================================
// Profiles
// =============================================================================

extern "C" char* pc_load_profiles_json(void) {
    if (!g_manager) { set_error("not initialized"); return nullptr; }
    json::Value arr = json::Value::make_array();
    for (const auto& p : g_manager->profiles()) arr.push_back(profile_to_json(p));
    return dup_str(json::encode(arr, /*pretty=*/false));
}

extern "C" char* pc_save_profile_json(const char* profile_json) {
    if (!g_manager) { set_error("not initialized"); return nullptr; }
    json::Value v;
    std::string err;
    if (!json::decode(profile_json ? profile_json : "", v, &err)) {
        set_error("Bad profile JSON: " + err);
        return nullptr;
    }
    db::ConnectionProfile p = profile_from_json(v);
    std::string id = g_manager->upsert(std::move(p));
    for (const auto& saved : g_manager->profiles()) {
        if (saved.id == id) return dup_str(json::encode(profile_to_json(saved), false));
    }
    set_error("Profile vanished after save");
    return nullptr;
}

extern "C" bool pc_delete_profile(const char* id) {
    if (!g_manager) { set_error("not initialized"); return false; }
    g_manager->remove(id ? id : "");
    return true;
}

// ---------------------------------------------------------------------------
// Saved queries
// ---------------------------------------------------------------------------

extern "C" char* pc_load_queries_json(void) {
    json::Value arr = load_queries_array();
    return dup_str(json::encode(arr, /*pretty=*/false));
}

extern "C" char* pc_save_query_json(const char* query_json) {
    json::Value v;
    std::string err;
    if (!json::decode(query_json ? query_json : "", v, &err) || !v.is_object()) {
        set_error("Bad query JSON: " + err);
        return nullptr;
    }
    if (!v.has("id") || v.at("id").as_string().empty()) {
        v["id"] = make_random_id();
    }
    v["updated_at"] = utc_now_iso8601();

    json::Value arr = load_queries_array();
    bool found = false;
    for (auto& item : arr.array()) {
        if (item.is_object() && item.has("id") &&
            item.at("id").as_string() == v.at("id").as_string()) {
            item = v;
            found = true;
            break;
        }
    }
    if (!found) arr.push_back(v);
    if (!save_queries_array(arr)) {
        set_error("Failed to write queries.json");
        return nullptr;
    }
    return dup_str(json::encode(v, /*pretty=*/false));
}

extern "C" bool pc_delete_query(const char* id) {
    if (!id || !*id) { set_error("empty id"); return false; }
    json::Value arr = load_queries_array();
    auto& a = arr.array();
    a.erase(std::remove_if(a.begin(), a.end(), [&](const json::Value& v) {
        return v.is_object() && v.has("id") && v.at("id").as_string() == id;
    }), a.end());
    return save_queries_array(arr);
}

// ---------------------------------------------------------------------------
// Local Postgres
// ---------------------------------------------------------------------------

extern "C" int pc_local_pg_status(void) {
#if PANCAKES_HAS_POSTGRES
    auto& lpg = services::LocalPg::instance();
    switch (lpg.status()) {
        case services::LocalPgStatus::Stopped:         return 0;
        case services::LocalPgStatus::Running:         return 1;
        case services::LocalPgStatus::MissingBinaries: return 2;
    }
#endif
    return 2;
}

extern "C" char* pc_local_pg_binaries_dir(void) {
#if PANCAKES_HAS_POSTGRES
    return dup_str(services::LocalPg::instance().binaries_dir());
#else
    return dup_str("");
#endif
}

extern "C" char* pc_local_pg_log_path(void) {
#if PANCAKES_HAS_POSTGRES
    return dup_str(services::LocalPg::instance().log_path());
#else
    return dup_str("");
#endif
}

extern "C" char* pc_local_pg_log_tail(void) {
#if PANCAKES_HAS_POSTGRES
    return dup_str(services::LocalPg::instance().log_tail());
#else
    return dup_str("");
#endif
}

extern "C" bool pc_local_pg_start(void) {
#if PANCAKES_HAS_POSTGRES
    std::string err;
    if (services::LocalPg::instance().start(err)) return true;
    set_error(err);
    return false;
#else
    set_error("Postgres support not compiled in");
    return false;
#endif
}

extern "C" bool pc_local_pg_stop(void) {
#if PANCAKES_HAS_POSTGRES
    std::string err;
    if (services::LocalPg::instance().stop(err)) return true;
    set_error(err);
    return false;
#else
    set_error("Postgres support not compiled in");
    return false;
#endif
}

extern "C" int pc_local_pg_port(void) {
#if PANCAKES_HAS_POSTGRES
    return services::LocalPg::instance().port();
#else
    return 0;
#endif
}

extern "C" char* pc_local_pg_ensure_profile(void) {
#if PANCAKES_HAS_POSTGRES
    if (!g_manager) { set_error("not initialized"); return nullptr; }
    auto& lpg = services::LocalPg::instance();

    // Try to find an existing profile flagged as managed by Pancakes — but
    // refresh its host/port/user/database so it reflects the current local
    // service. The chosen port is dynamic now, so a stale profile from a
    // previous run could otherwise point at the wrong port.
    for (const auto& p : g_manager->profiles()) {
        auto it = p.options.find("managed_by_pancakes");
        if (it != p.options.end() && it->second == "true" &&
            p.driver == db::DriverKind::Postgres) {
            db::ConnectionProfile updated = p;
            updated.host     = "127.0.0.1";
            updated.port     = lpg.port();
            updated.database = lpg.default_database();
            updated.user     = lpg.default_user();
            updated.password = "";
            std::string id = g_manager->upsert(updated);
            for (const auto& saved : g_manager->profiles()) {
                if (saved.id == id) {
                    return dup_str(json::encode(profile_to_json(saved), false));
                }
            }
        }
    }

    // Otherwise create one and persist it.
    db::ConnectionProfile p;
    p.name     = "Local Postgres";
    p.driver   = db::DriverKind::Postgres;
    p.host     = "127.0.0.1";
    p.port     = lpg.port();
    p.database = lpg.default_database();
    p.user     = lpg.default_user();
    p.password = "";
    p.options["managed_by_pancakes"] = "true";
    std::string id = g_manager->upsert(std::move(p));
    for (const auto& saved : g_manager->profiles()) {
        if (saved.id == id) {
            return dup_str(json::encode(profile_to_json(saved), false));
        }
    }
    set_error("Profile vanished after save");
    return nullptr;
#else
    set_error("Postgres support not compiled in");
    return nullptr;
#endif
}

extern "C" bool pc_create_sqlite(const char* path) {
#if PANCAKES_HAS_SQLITE
    if (!path || !*path) { set_error("empty path"); return false; }
    if (paths::file_exists(path)) {
        set_error("file already exists");
        return false;
    }
    sqlite3* db = nullptr;
    int rc = sqlite3_open_v2(path, &db,
        SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE, nullptr);
    if (rc != SQLITE_OK) {
        set_error(db ? sqlite3_errmsg(db) : "open failed");
        if (db) sqlite3_close(db);
        return false;
    }
    // Force the file header to be written so a freshly-created DB is
    // recognized by other tools immediately.
    char* errmsg = nullptr;
    rc = sqlite3_exec(db,
        "PRAGMA user_version = 0; PRAGMA journal_mode = WAL;",
        nullptr, nullptr, &errmsg);
    if (rc != SQLITE_OK) {
        set_error(errmsg ? errmsg : "init failed");
        if (errmsg) sqlite3_free(errmsg);
        sqlite3_close(db);
        return false;
    }
    sqlite3_close(db);
    return true;
#else
    set_error("SQLite not available in this build");
    return false;
#endif
}

// =============================================================================
// Connections
// =============================================================================

struct PCConnection {
    // Connections lifetime: ad-hoc (transient) ones own a unique_ptr; profile
    // ones are borrowed from the ConnectionManager (which keeps the unique_ptr).
    std::unique_ptr<db::Connection> owned;
    db::Connection* borrowed = nullptr;
    db::Connection* get() { return owned ? owned.get() : borrowed; }
};

extern "C" PCConnection* pc_open(const char* profile_id) {
    if (!g_manager) { set_error("not initialized"); return nullptr; }
    std::string err;
    db::Connection* conn = g_manager->open(profile_id ? profile_id : "", err);
    if (!conn) { set_error(err); return nullptr; }
    auto* h = new PCConnection;
    h->borrowed = conn;
    return h;
}

extern "C" PCConnection* pc_open_transient(const char* profile_json) {
    if (!g_manager) { set_error("not initialized"); return nullptr; }
    json::Value v;
    std::string err;
    if (!json::decode(profile_json ? profile_json : "", v, &err)) {
        set_error("Bad profile JSON: " + err);
        return nullptr;
    }
    db::ConnectionProfile p = profile_from_json(v);
    db::Driver* drv = db::find_driver(p.driver);
    if (!drv) { set_error("Driver not available"); return nullptr; }
    auto conn = drv->connect(p, err);
    if (!conn) { set_error(err); return nullptr; }
    auto* h = new PCConnection;
    h->owned = std::move(conn);
    return h;
}

extern "C" void pc_close(PCConnection* c) {
    delete c;
}

// =============================================================================
// Schema
// =============================================================================

extern "C" char* pc_schema_json(PCConnection* c, bool lazy) {
    if (!c || !c->get()) { set_error("invalid connection"); return nullptr; }
    db::SchemaNode root = c->get()->load_schema(lazy);
    return dup_str(json::encode(schema_to_json(root), false));
}

extern "C" char* pc_schema_expand_json(PCConnection* c, const char* kind, const char* name) {
    if (!c || !c->get()) { set_error("invalid connection"); return nullptr; }
    db::SchemaNode hint;
    hint.kind = kind ? kind : "";
    hint.name = name ? name : "";
    auto kids = c->get()->expand_schema_node(hint);
    json::Value arr = json::Value::make_array();
    for (const auto& k : kids) arr.push_back(schema_to_json(k));
    return dup_str(json::encode(arr, false));
}

extern "C" char* pc_diagram_json(PCConnection* c) {
    if (!c || !c->get()) { set_error("invalid connection"); return nullptr; }
    db::DiagramData d = c->get()->load_diagram();

    json::Value root = json::Value::make_object();
    json::Value tables = json::Value::make_array();
    for (const auto& t : d.tables) {
        json::Value tv = json::Value::make_object();
        tv["name"] = t.name;
        json::Value cols = json::Value::make_array();
        for (const auto& col : t.columns) {
            json::Value cv = json::Value::make_object();
            cv["name"] = col.name;
            cv["type"] = col.type;
            cv["pk"] = col.primary_key;
            cv["nullable"] = col.nullable;
            cols.push_back(cv);
        }
        tv["columns"] = cols;
        tables.push_back(tv);
    }
    root["tables"] = tables;

    json::Value fks = json::Value::make_array();
    for (const auto& fk : d.foreign_keys) {
        json::Value v = json::Value::make_object();
        v["from_table"]  = fk.from_table;
        v["from_column"] = fk.from_column;
        v["to_table"]    = fk.to_table;
        v["to_column"]   = fk.to_column;
        fks.push_back(v);
    }
    root["foreign_keys"] = fks;
    return dup_str(json::encode(root, false));
}

// =============================================================================
// Query execution
// =============================================================================

struct PCResult {
    db::ResultSet rs;
    // type_name strings need stable storage for the const char* return.
    // ColumnInfo keeps them, so we just hand back pointers into rs.
};

extern "C" PCResult* pc_execute(PCConnection* c, const char* sql) {
    auto* r = new PCResult;
    if (!c || !c->get()) {
        r->rs.error = "invalid connection";
        return r;
    }
    r->rs = c->get()->execute(sql ? sql : "");
    return r;
}

extern "C" void pc_result_free(PCResult* r) { delete r; }

extern "C" const char* pc_result_error(PCResult* r) {
    return r ? r->rs.error.c_str() : "(null result)";
}
extern "C" double pc_result_elapsed_ms(PCResult* r) {
    return r ? r->rs.elapsed_ms : 0.0;
}
extern "C" int64_t pc_result_rows_affected(PCResult* r) {
    return r ? r->rs.rows_affected : 0;
}
extern "C" int64_t pc_result_last_insert_id(PCResult* r) {
    return r ? r->rs.last_insert_id : 0;
}
extern "C" int pc_result_column_count(PCResult* r) {
    return r ? (int)r->rs.columns.size() : 0;
}
extern "C" const char* pc_result_column_name(PCResult* r, int col) {
    if (!r || col < 0 || col >= (int)r->rs.columns.size()) return "";
    return r->rs.columns[col].name.c_str();
}
extern "C" const char* pc_result_column_type(PCResult* r, int col) {
    if (!r || col < 0 || col >= (int)r->rs.columns.size()) return "";
    return r->rs.columns[col].type_name.c_str();
}
extern "C" int64_t pc_result_row_count(PCResult* r) {
    return r ? (int64_t)r->rs.rows.size() : 0;
}
extern "C" const char* pc_result_cell(PCResult* r, int64_t row, int col, bool* is_null) {
    if (!r || row < 0 || row >= (int64_t)r->rs.rows.size() ||
        col < 0 || col >= (int)r->rs.columns.size()) {
        if (is_null) *is_null = true;
        return "";
    }
    const auto& cell = r->rs.rows[row][col];
    if (is_null) *is_null = cell.is_null;
    return cell.is_null ? "" : cell.text.c_str();
}

// ---------------------------------------------------------------------------
// Local-service plumbing for MySQL / Valkey / Mongo / Cassandra
// ---------------------------------------------------------------------------
//
// All four follow the same shape, so the bodies below are intentionally
// repetitive — each service exposes a singleton `instance()` with the same
// surface (status/start/stop/log_*). Templating across them would obscure
// the per-service knobs (e.g., URI format) and isn't worth the savings.

namespace {
template <typename Status>
int status_to_int(Status s) {
    // 0 = stopped, 1 = running, 2 = missing_binaries — same convention as
    // the existing pc_local_pg_status.
    using S = std::underlying_type_t<Status>;
    return static_cast<int>(static_cast<S>(s));
}
}

extern "C" int pc_local_mysql_status(void) {
    return status_to_int(services::LocalMysql::instance().status());
}
extern "C" char* pc_local_mysql_binaries_dir(void) {
    return dup_str(services::LocalMysql::instance().binaries_dir());
}
extern "C" char* pc_local_mysql_log_path(void) {
    return dup_str(services::LocalMysql::instance().log_path());
}
extern "C" char* pc_local_mysql_log_tail(void) {
    return dup_str(services::LocalMysql::instance().log_tail());
}
extern "C" bool pc_local_mysql_start(void) {
    std::string err;
    if (services::LocalMysql::instance().start(err)) return true;
    set_error(err);
    return false;
}
extern "C" bool pc_local_mysql_stop(void) {
    std::string err;
    if (services::LocalMysql::instance().stop(err)) return true;
    set_error(err);
    return false;
}
extern "C" int pc_local_mysql_port(void) {
    return services::LocalMysql::instance().port();
}
extern "C" char* pc_local_mysql_ensure_profile(void) {
    if (!g_manager) { set_error("not initialized"); return nullptr; }
    auto& svc = services::LocalMysql::instance();
    for (const auto& p : g_manager->profiles()) {
        auto it = p.options.find("managed_by_pancakes");
        if (it != p.options.end() && it->second == "true" &&
            p.driver == db::DriverKind::MySQL) {
            db::ConnectionProfile updated = p;
            updated.host     = "127.0.0.1";
            updated.port     = svc.port();
            updated.database = svc.default_database();
            updated.user     = svc.default_user();
            updated.password = "";
            std::string id = g_manager->upsert(updated);
            for (const auto& saved : g_manager->profiles()) {
                if (saved.id == id) {
                    return dup_str(json::encode(profile_to_json(saved), false));
                }
            }
        }
    }
    db::ConnectionProfile p;
    p.name     = "Local MySQL";
    p.driver   = db::DriverKind::MySQL;
    p.host     = "127.0.0.1";
    p.port     = svc.port();
    p.database = svc.default_database();
    p.user     = svc.default_user();
    p.password = "";
    p.options["managed_by_pancakes"] = "true";
    std::string id = g_manager->upsert(std::move(p));
    for (const auto& saved : g_manager->profiles()) {
        if (saved.id == id) {
            return dup_str(json::encode(profile_to_json(saved), false));
        }
    }
    set_error("Profile vanished after save");
    return nullptr;
}

extern "C" int pc_local_valkey_status(void) {
    return status_to_int(services::LocalValkey::instance().status());
}
extern "C" char* pc_local_valkey_binaries_dir(void) {
    return dup_str(services::LocalValkey::instance().binaries_dir());
}
extern "C" char* pc_local_valkey_log_path(void) {
    return dup_str(services::LocalValkey::instance().log_path());
}
extern "C" char* pc_local_valkey_log_tail(void) {
    return dup_str(services::LocalValkey::instance().log_tail());
}
extern "C" bool pc_local_valkey_start(void) {
    std::string err;
    if (services::LocalValkey::instance().start(err)) return true;
    set_error(err);
    return false;
}
extern "C" bool pc_local_valkey_stop(void) {
    std::string err;
    if (services::LocalValkey::instance().stop(err)) return true;
    set_error(err);
    return false;
}
extern "C" int pc_local_valkey_port(void) {
    return services::LocalValkey::instance().port();
}
extern "C" char* pc_local_valkey_uri(void) {
    return dup_str(services::LocalValkey::instance().connection_uri());
}

extern "C" int pc_local_mongo_status(void) {
    return status_to_int(services::LocalMongo::instance().status());
}
extern "C" char* pc_local_mongo_binaries_dir(void) {
    return dup_str(services::LocalMongo::instance().binaries_dir());
}
extern "C" char* pc_local_mongo_log_path(void) {
    return dup_str(services::LocalMongo::instance().log_path());
}
extern "C" char* pc_local_mongo_log_tail(void) {
    return dup_str(services::LocalMongo::instance().log_tail());
}
extern "C" bool pc_local_mongo_start(void) {
    std::string err;
    if (services::LocalMongo::instance().start(err)) return true;
    set_error(err);
    return false;
}
extern "C" bool pc_local_mongo_stop(void) {
    std::string err;
    if (services::LocalMongo::instance().stop(err)) return true;
    set_error(err);
    return false;
}
extern "C" int pc_local_mongo_port(void) {
    return services::LocalMongo::instance().port();
}
extern "C" char* pc_local_mongo_uri(void) {
    return dup_str(services::LocalMongo::instance().connection_uri());
}

extern "C" int pc_local_cassandra_status(void) {
    return status_to_int(services::LocalCassandra::instance().status());
}
extern "C" char* pc_local_cassandra_binaries_dir(void) {
    return dup_str(services::LocalCassandra::instance().binaries_dir());
}
extern "C" char* pc_local_cassandra_log_path(void) {
    return dup_str(services::LocalCassandra::instance().log_path());
}
extern "C" char* pc_local_cassandra_log_tail(void) {
    return dup_str(services::LocalCassandra::instance().log_tail());
}
extern "C" bool pc_local_cassandra_start(void) {
    std::string err;
    if (services::LocalCassandra::instance().start(err)) return true;
    set_error(err);
    return false;
}
extern "C" bool pc_local_cassandra_stop(void) {
    std::string err;
    if (services::LocalCassandra::instance().stop(err)) return true;
    set_error(err);
    return false;
}
extern "C" int pc_local_cassandra_port(void) {
    return services::LocalCassandra::instance().port();
}
extern "C" char* pc_local_cassandra_uri(void) {
    return dup_str(services::LocalCassandra::instance().connection_uri());
}

// ---------------------------------------------------------------------------
// Lakehouse: build (or update) a DuckDB profile pointing at a parquet/delta/
// iceberg path so the next pc_open() shows the table in the schema tree.
// ---------------------------------------------------------------------------

extern "C" char* pc_open_lakehouse(const char* format, const char* path) {
    if (!g_manager) { set_error("not initialized"); return nullptr; }
    if (!format || !path || !*path) {
        set_error("format and path are required");
        return nullptr;
    }
    std::string fmt = format;
    std::string opt_key;
    if (fmt == "parquet")      opt_key = "attach_parquet";
    else if (fmt == "delta")   opt_key = "attach_delta";
    else if (fmt == "iceberg") opt_key = "attach_iceberg";
    else { set_error("unknown format: " + fmt); return nullptr; }

    // Use the basename for the profile name so the user recognizes it in
    // the connection picker.
    std::string p = path;
    size_t slash = p.find_last_of('/');
    std::string base = slash == std::string::npos ? p : p.substr(slash + 1);
    if (base.empty()) base = "Lakehouse";

    db::ConnectionProfile prof;
    prof.name     = base + " (" + fmt + ")";
    prof.driver   = db::DriverKind::DuckDB;
    prof.database = ":memory:";
    prof.options[opt_key] = path;
    std::string id = g_manager->upsert(std::move(prof));
    for (const auto& saved : g_manager->profiles()) {
        if (saved.id == id) {
            return dup_str(json::encode(profile_to_json(saved), false));
        }
    }
    set_error("Profile vanished after save");
    return nullptr;
}
