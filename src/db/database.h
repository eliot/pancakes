// Database abstraction layer. Drivers (SQLite, Postgres, MySQL, etc.) implement
// these interfaces. The UI talks only to these types.
#pragma once

#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace pancakes::db {

enum class DriverKind {
    SQLite,
    Postgres,
    MySQL,
    DuckDB,
    Unknown,
};

const char* driver_kind_name(DriverKind k);
DriverKind driver_kind_from_name(const std::string& s);

// A user-saved connection profile. Drivers interpret the fields they care about.
struct ConnectionProfile {
    std::string id;            // stable uuid-ish identifier
    std::string name;          // human-readable
    DriverKind  driver = DriverKind::SQLite;
    std::string host;
    int         port = 0;
    std::string database;      // file path for SQLite, dbname elsewhere
    std::string user;
    std::string password;      // stored plain (TODO: keychain integration)
    std::map<std::string, std::string> options;
};

enum class ColumnType {
    Integer,
    Real,
    Text,
    Blob,
    Boolean,
    DateTime,
    Null,
    Unknown,
};

struct ColumnInfo {
    std::string name;
    std::string type_name;     // raw type string from the driver
    ColumnType  type = ColumnType::Unknown;
    bool        nullable = true;
    bool        primary_key = false;
};

struct Cell {
    bool        is_null = true;
    std::string text;          // string representation of the value
};

struct ResultSet {
    std::vector<ColumnInfo>            columns;
    std::vector<std::vector<Cell>>     rows;
    int64_t                            rows_affected = 0;
    int64_t                            last_insert_id = 0;
    double                             elapsed_ms = 0;
    std::string                        error;
    bool ok() const { return error.empty(); }
};

// A schema-tree node (database -> schema -> table -> column).
struct SchemaNode {
    std::string name;
    std::string kind;          // "database", "schema", "table", "view", "column", ...
    std::string detail;        // e.g., column type or row count, optional
    std::vector<SchemaNode> children;
    bool        is_lazy = false;   // children loaded on demand
};

// Diagram-friendly view of the schema: tables with full column data plus FK
// edges between them. Used to render an ER-style diagram.
struct DiagramColumn {
    std::string name;
    std::string type;
    bool        primary_key = false;
    bool        nullable    = true;
};

struct DiagramTable {
    std::string                name;
    std::vector<DiagramColumn> columns;
};

struct ForeignKey {
    std::string from_table;
    std::string from_column;
    std::string to_table;
    std::string to_column;
};

struct DiagramData {
    std::vector<DiagramTable> tables;
    std::vector<ForeignKey>   foreign_keys;
};

class Connection {
public:
    virtual ~Connection() = default;
    virtual bool is_open() const = 0;
    virtual void close() = 0;
    virtual std::string last_error() const = 0;

    // Execute a single SQL statement and return its results. For multi-statement
    // input the caller should split first.
    virtual ResultSet execute(const std::string& sql) = 0;

    // Build the schema tree. Callers may pass `lazy=true` to defer expensive
    // children, in which case nodes are populated with `is_lazy=true` and the
    // UI must call `expand_schema_node` on demand.
    virtual SchemaNode load_schema(bool lazy = true) = 0;
    virtual std::vector<SchemaNode> expand_schema_node(const SchemaNode& node) {
        return {};
    }

    // Tables + columns + foreign keys for the ER diagram view. Default
    // implementation returns an empty diagram; drivers should override.
    virtual DiagramData load_diagram() { return {}; }
};

class Driver {
public:
    virtual ~Driver() = default;
    virtual DriverKind kind() const = 0;
    virtual const char* display_name() const = 0;
    virtual std::unique_ptr<Connection> connect(const ConnectionProfile& p,
                                                std::string& err) = 0;
};

// Driver registry. Backends call register_driver() at app start.
void register_driver(std::unique_ptr<Driver> d);
Driver* find_driver(DriverKind k);
std::vector<Driver*> all_drivers();

}  // namespace pancakes::db
