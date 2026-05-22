// Pancakes core — C ABI used by the SwiftUI macOS frontend.
//
// All strings are UTF-8 / null-terminated. Functions returning `char*` allocate
// on the heap; release them with pc_free_string(). Functions returning a
// handle (PCConnection*, PCResult*) hand off ownership; release them with
// pc_close()/pc_result_free(). Errors that don't return a handle are surfaced
// through pc_last_error() (per-thread).
#ifndef PANCAKES_C_H
#define PANCAKES_C_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct PCConnection PCConnection;
typedef struct PCResult     PCResult;

// One-time initialization. Must be called before any other function.
// `config_path` is the absolute path to the JSON profile store; pass NULL to
// use the platform default (~/Library/Application Support/Pancakes/connections.json
// on macOS, $XDG_DATA_HOME/pancakes/connections.json elsewhere).
void pc_init(const char* config_path);

// Default config path the C side would use when given NULL above.
char* pc_default_config_path(void);

// Directory where Pancakes-managed SQLite databases live by default
// (~/Library/Application Support/Pancakes/databases on macOS). The directory
// is created if missing.
char* pc_databases_dir(void);

// Last error produced by a function on this thread. Always non-NULL; may be "".
const char* pc_last_error(void);

void pc_free_string(char* s);

// ---------------------------------------------------------------------------
// Profiles (saved connections)
// ---------------------------------------------------------------------------
// Profile JSON shape:
//   {
//     "id": "...",                   // assigned on first save
//     "name": "...",
//     "driver": "sqlite|postgres|mysql",
//     "host": "...",
//     "port": 5432,
//     "database": "...",             // file path for sqlite
//     "user": "...",
//     "password": "...",
//     "options": { "key": "value" }
//   }

// Returns a JSON array of all saved profiles.
char* pc_load_profiles_json(void);

// Insert/update a profile. Returns the JSON for the saved profile (with
// `id` filled in) or NULL on error.
char* pc_save_profile_json(const char* profile_json);

// Returns true on success.
bool pc_delete_profile(const char* id);

// ---------------------------------------------------------------------------
// Saved queries
// ---------------------------------------------------------------------------
// Saved-query JSON shape:
//   {
//     "id": "...",                  // assigned on first save
//     "name": "Active users",
//     "sql": "SELECT ...",
//     "connection_id": "abc...",    // optional; "" if global
//     "updated_at": "2026-04-30T17:00:00Z"
//   }

char* pc_load_queries_json(void);
char* pc_save_query_json(const char* query_json);   // returns saved JSON (with id)
bool  pc_delete_query(const char* id);

// ---------------------------------------------------------------------------
// Local Postgres
// ---------------------------------------------------------------------------
// Pancakes can manage its own private Postgres cluster, isolated from any
// system Postgres the user already runs.
//
// Status values:
//   0 = stopped
//   1 = running
//   2 = postgres binaries not found
int  pc_local_pg_status(void);

// Where the binaries were detected. Empty string if none found.
char* pc_local_pg_binaries_dir(void);

// Path to the postgres log file. Always non-NULL.
char* pc_local_pg_log_path(void);
char* pc_local_pg_log_tail(void);

// On first start, runs initdb. Returns true on success; on failure use
// pc_last_error().
bool pc_local_pg_start(void);
bool pc_local_pg_stop(void);

// The TCP port the local instance is configured to use. Resolved lazily
// (prefers the standard port for the service, sliding up if it's busy).
int  pc_local_pg_port(void);

// Saves (or returns the existing) connection profile pointing at the local
// instance. Returns the profile JSON.
char* pc_local_pg_ensure_profile(void);

// ---------------------------------------------------------------------------
// Local MySQL / MariaDB
// ---------------------------------------------------------------------------
int   pc_local_mysql_status(void);          // 0=stopped, 1=running, 2=missing
char* pc_local_mysql_binaries_dir(void);
char* pc_local_mysql_log_path(void);
char* pc_local_mysql_log_tail(void);
bool  pc_local_mysql_start(void);
bool  pc_local_mysql_stop(void);
int   pc_local_mysql_port(void);
char* pc_local_mysql_ensure_profile(void);

// ---------------------------------------------------------------------------
// Local Valkey / Redis
// ---------------------------------------------------------------------------
int   pc_local_valkey_status(void);
char* pc_local_valkey_binaries_dir(void);
char* pc_local_valkey_log_path(void);
char* pc_local_valkey_log_tail(void);
bool  pc_local_valkey_start(void);
bool  pc_local_valkey_stop(void);
int   pc_local_valkey_port(void);
char* pc_local_valkey_uri(void);            // redis://127.0.0.1:<port>

// ---------------------------------------------------------------------------
// Local MongoDB
// ---------------------------------------------------------------------------
int   pc_local_mongo_status(void);
char* pc_local_mongo_binaries_dir(void);
char* pc_local_mongo_log_path(void);
char* pc_local_mongo_log_tail(void);
bool  pc_local_mongo_start(void);
bool  pc_local_mongo_stop(void);
int   pc_local_mongo_port(void);
char* pc_local_mongo_uri(void);             // mongodb://127.0.0.1:<port>

// ---------------------------------------------------------------------------
// Local Cassandra
// ---------------------------------------------------------------------------
int   pc_local_cassandra_status(void);
char* pc_local_cassandra_binaries_dir(void);
char* pc_local_cassandra_log_path(void);
char* pc_local_cassandra_log_tail(void);
bool  pc_local_cassandra_start(void);
bool  pc_local_cassandra_stop(void);
int   pc_local_cassandra_port(void);
char* pc_local_cassandra_uri(void);         // cqlsh 127.0.0.1 <port>

// ---------------------------------------------------------------------------
// DuckDB convenience: build a connection profile for a parquet/delta/iceberg
// path. `format` is one of "parquet", "delta", "iceberg". Returns the saved
// profile JSON (with id) and selects it for opening.
// ---------------------------------------------------------------------------
char* pc_open_lakehouse(const char* format, const char* path);

// ---------------------------------------------------------------------------
// Database creation
// ---------------------------------------------------------------------------

// Create an empty SQLite database file at `path`. The file must not already
// exist (use the standard "Save" file dialog's "replace?" flow on the UI side
// if overwrite is desired). Returns true on success; on failure the reason
// is in pc_last_error().
bool pc_create_sqlite(const char* path);

// ---------------------------------------------------------------------------
// Connections
// ---------------------------------------------------------------------------

// Open the connection for the given saved profile id. Returns NULL if the
// driver is unknown or the connection fails (use pc_last_error()).
PCConnection* pc_open(const char* profile_id);

// Open an ad-hoc connection from a JSON profile (without saving it). Useful
// for "Test connection".
PCConnection* pc_open_transient(const char* profile_json);

void pc_close(PCConnection* c);

// ---------------------------------------------------------------------------
// Schema
// ---------------------------------------------------------------------------
// Returns a JSON tree:
//   {
//     "name": "main", "kind": "database",
//     "children": [
//       { "name": "Tables", "kind": "folder", "children": [
//           { "name": "users", "kind": "table", "lazy": true }
//       ]}
//     ]
//   }

char* pc_schema_json(PCConnection* c, bool lazy);

// Expand a single lazy node — pass its kind and name. Returns a JSON array of
// its children.
char* pc_schema_expand_json(PCConnection* c, const char* kind, const char* name);

// ER-style diagram of the database. JSON shape:
//   {
//     "tables": [
//       { "name": "users",
//         "columns": [
//           {"name":"id","type":"INTEGER","pk":true,"nullable":false},
//           ...
//         ]}
//     ],
//     "foreign_keys": [
//       {"from_table":"posts","from_column":"user_id",
//        "to_table":"users","to_column":"id"}
//     ]
//   }
char* pc_diagram_json(PCConnection* c);

// ---------------------------------------------------------------------------
// Query execution
// ---------------------------------------------------------------------------

// Execute a single SQL statement. Always returns a non-NULL result handle;
// inspect pc_result_error() for failures.
PCResult* pc_execute(PCConnection* c, const char* sql);
void pc_result_free(PCResult* r);

const char* pc_result_error(PCResult* r);
double      pc_result_elapsed_ms(PCResult* r);
int64_t     pc_result_rows_affected(PCResult* r);
int64_t     pc_result_last_insert_id(PCResult* r);

int         pc_result_column_count(PCResult* r);
const char* pc_result_column_name(PCResult* r, int col);
const char* pc_result_column_type(PCResult* r, int col);

int64_t     pc_result_row_count(PCResult* r);
// Returns a pointer to UTF-8 cell text valid until the result is freed.
// Sets *is_null to true and returns "" for NULL cells.
const char* pc_result_cell(PCResult* r, int64_t row, int col, bool* is_null);

#ifdef __cplusplus
}
#endif

#endif  // PANCAKES_C_H
