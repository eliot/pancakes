import Foundation
import PancakesCore

// Swifty mirrors of the C/JSON shapes returned by the core. We decode JSON
// here rather than poking at C structs because the JSON surface is the
// stable contract.

enum DriverKind: String, Codable, CaseIterable, Identifiable {
    case sqlite, postgres, mysql, duckdb
    var id: String { rawValue }
    var displayName: String {
        switch self {
        case .sqlite:   return "SQLite"
        case .postgres: return "PostgreSQL"
        case .mysql:    return "MySQL"
        case .duckdb:   return "DuckDB"
        }
    }
}

struct ConnectionProfile: Codable, Identifiable, Hashable {
    var id: String = ""
    var name: String = ""
    var driver: DriverKind = .sqlite
    var host: String = ""
    var port: Int = 0
    var database: String = ""
    var user: String = ""
    var password: String = ""
    var options: [String: String] = [:]

    static func defaultSQLite() -> ConnectionProfile {
        ConnectionProfile(name: "New SQLite", driver: .sqlite)
    }
}

// MARK: - Saved queries

struct SavedQuery: Codable, Identifiable, Hashable {
    var id: String = ""
    var name: String = ""
    var sql: String = ""
    // Empty string = global (no specific connection scope).
    var connection_id: String = ""
    var updated_at: String = ""
}

@MainActor
final class QueryStore: ObservableObject {
    @Published private(set) var queries: [SavedQuery] = []

    init() { reload() }

    func reload() {
        guard let cstr = pc_load_queries_json() else {
            queries = []
            return
        }
        defer { pc_free_string(cstr) }
        let json = String(cString: cstr)
        queries = (try? JSONDecoder().decode([SavedQuery].self,
                                             from: Data(json.utf8))) ?? []
        // Newest first.
        queries.sort { $0.updated_at > $1.updated_at }
    }

    @discardableResult
    func save(_ q: SavedQuery) -> SavedQuery? {
        guard let json = try? String(data: JSONEncoder().encode(q), encoding: .utf8)
        else { return nil }
        guard let cstr = pc_save_query_json(json) else { return nil }
        defer { pc_free_string(cstr) }
        let saved = try? JSONDecoder().decode(SavedQuery.self,
                                              from: Data(String(cString: cstr).utf8))
        reload()
        return saved
    }

    func delete(_ id: String) {
        _ = pc_delete_query(id)
        reload()
    }

    /// Returns the queries that should be visible for a given connection. We
    /// show queries scoped to that connection plus globally-saved ones.
    func queries(for connectionID: String?) -> [SavedQuery] {
        guard let id = connectionID, !id.isEmpty else {
            // No connection context — show everything.
            return queries
        }
        return queries.filter { $0.connection_id.isEmpty || $0.connection_id == id }
    }
}

// MARK: - Diagram

struct DiagramColumn: Codable, Hashable {
    let name: String
    let type: String
    let pk: Bool
    let nullable: Bool
}

struct DiagramTable: Codable, Identifiable, Hashable {
    let name: String
    let columns: [DiagramColumn]
    var id: String { name }
}

struct DiagramFK: Codable, Hashable, Identifiable {
    let from_table: String
    let from_column: String
    let to_table: String
    let to_column: String
    var id: String { "\(from_table).\(from_column) → \(to_table).\(to_column)" }
}

struct DiagramData: Codable {
    let tables: [DiagramTable]
    let foreign_keys: [DiagramFK]
}

struct SchemaNode: Codable, Identifiable, Hashable {
    let name: String
    let kind: String
    var detail: String? = nil
    var lazy: Bool? = nil
    var children: [SchemaNode]? = nil

    var id: String { kind + "::" + name }
    var hasChildren: Bool { (children?.isEmpty == false) || (lazy == true) }
    var isExpandable: Bool { hasChildren }
}

// Result-set wrapper that owns the underlying C handle and exposes Swifty
// access. Cells are read on demand to avoid pre-copying large result sets
// into Swift memory.
//
// Marked @unchecked Sendable: the underlying handle is created on a
// background queue (during async execute), then read-only from the main
// actor for display. We never mutate the handle from multiple threads.
final class QueryResult: ObservableObject, Identifiable, @unchecked Sendable {
    let id = UUID()
    private let handle: OpaquePointer
    let columns: [Column]
    let rowCount: Int
    let elapsedMs: Double
    let rowsAffected: Int64
    let error: String

    struct Column: Hashable {
        let name: String
        let type: String
    }

    init(handle: OpaquePointer) {
        self.handle = handle
        self.error = String(cString: pc_result_error(handle))
        self.elapsedMs = pc_result_elapsed_ms(handle)
        self.rowsAffected = pc_result_rows_affected(handle)
        self.rowCount = Int(pc_result_row_count(handle))
        let colCount = Int(pc_result_column_count(handle))
        self.columns = (0..<colCount).map { i in
            let n = String(cString: pc_result_column_name(handle, Int32(i)))
            let t = String(cString: pc_result_column_type(handle, Int32(i)))
            return Column(name: n, type: t)
        }
    }

    deinit {
        pc_result_free(handle)
    }

    func cell(row: Int, col: Int) -> (String, Bool) {
        var isNull = false
        let ptr = pc_result_cell(handle, Int64(row), Int32(col), &isNull)
        if let ptr = ptr {
            return (String(cString: ptr), isNull)
        }
        return ("", true)
    }
}

// Connection wrapper that owns a PCConnection*. @unchecked Sendable so we
// can hand a single connection to a background Task for `execute`; we
// serialize use ourselves (no concurrent queries against the same handle).
final class LiveConnection: ObservableObject, Identifiable, @unchecked Sendable {
    let profile: ConnectionProfile
    private let handle: OpaquePointer

    init?(profile: ConnectionProfile) {
        self.profile = profile
        guard let h = pc_open(profile.id) else { return nil }
        self.handle = h
    }

    var id: String { profile.id }

    deinit { pc_close(handle) }

    func execute(_ sql: String) -> QueryResult {
        let h = pc_execute(handle, sql)!
        return QueryResult(handle: h)
    }

    func loadSchema(lazy: Bool = true) -> SchemaNode? {
        guard let cstr = pc_schema_json(handle, lazy) else { return nil }
        defer { pc_free_string(cstr) }
        let json = String(cString: cstr)
        return try? JSONDecoder().decode(SchemaNode.self,
                                         from: Data(json.utf8))
    }

    func expand(node: SchemaNode) -> [SchemaNode] {
        guard let cstr = pc_schema_expand_json(handle, node.kind, node.name) else { return [] }
        defer { pc_free_string(cstr) }
        let json = String(cString: cstr)
        return (try? JSONDecoder().decode([SchemaNode].self,
                                          from: Data(json.utf8))) ?? []
    }

    func loadDiagram() -> DiagramData? {
        guard let cstr = pc_diagram_json(handle) else { return nil }
        defer { pc_free_string(cstr) }
        let json = String(cString: cstr)
        return try? JSONDecoder().decode(DiagramData.self,
                                         from: Data(json.utf8))
    }
}

// MARK: - Profile store

@MainActor
final class ConnectionStore: ObservableObject {
    @Published private(set) var profiles: [ConnectionProfile] = []
    @Published var openConnections: [String: LiveConnection] = [:]

    init() { reload() }

    func reload() {
        guard let cstr = pc_load_profiles_json() else {
            profiles = []
            return
        }
        defer { pc_free_string(cstr) }
        let json = String(cString: cstr)
        profiles = (try? JSONDecoder().decode([ConnectionProfile].self,
                                              from: Data(json.utf8))) ?? []
    }

    func save(_ profile: ConnectionProfile) -> ConnectionProfile? {
        let json = try? String(data: JSONEncoder().encode(profile), encoding: .utf8)
        guard let json = json else { return nil }
        guard let cstr = pc_save_profile_json(json) else { return nil }
        defer { pc_free_string(cstr) }
        let saved = try? JSONDecoder().decode(ConnectionProfile.self,
                                              from: Data(String(cString: cstr).utf8))
        reload()
        return saved
    }

    func delete(_ id: String) {
        _ = pc_delete_profile(id)
        if openConnections[id] != nil {
            openConnections.removeValue(forKey: id)
        }
        reload()
    }

    func open(_ profile: ConnectionProfile) -> LiveConnection? {
        if let live = openConnections[profile.id] { return live }
        guard let live = LiveConnection(profile: profile) else { return nil }
        openConnections[profile.id] = live
        return live
    }

    func close(_ id: String) {
        openConnections.removeValue(forKey: id)
    }

    static func lastError() -> String {
        String(cString: pc_last_error())
    }

    // Test a profile without saving it. Returns nil on success or the error string.
    static func testTransient(_ profile: ConnectionProfile) -> String? {
        let json = try? String(data: JSONEncoder().encode(profile), encoding: .utf8)
        guard let json = json else { return "encoding error" }
        guard let h = pc_open_transient(json) else {
            return String(cString: pc_last_error())
        }
        pc_close(h)
        return nil
    }

    // Create a new SQLite database file at `path`. Returns nil on success or
    // an error message.
    static func createSQLite(at path: String) -> String? {
        if pc_create_sqlite(path) { return nil }
        return String(cString: pc_last_error())
    }

    // Pancakes-managed databases directory, created on demand.
    static func databasesDir() -> URL {
        let cstr = pc_databases_dir()
        defer { if cstr != nil { pc_free_string(cstr) } }
        let path = cstr.map { String(cString: $0) } ?? NSTemporaryDirectory()
        return URL(fileURLWithPath: path, isDirectory: true)
    }

    // Returns a path within `dir` that doesn't collide with anything already
    // there: "Untitled.db", "Untitled 2.db", "Untitled 3.db", …
    static func uniquePath(in dir: URL, base: String, ext: String) -> URL {
        let fm = FileManager.default
        var i = 1
        while true {
            let name = i == 1 ? "\(base).\(ext)" : "\(base) \(i).\(ext)"
            let url = dir.appendingPathComponent(name)
            if !fm.fileExists(atPath: url.path) { return url }
            i += 1
        }
    }
}
