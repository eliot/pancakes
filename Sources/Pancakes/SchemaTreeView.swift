import SwiftUI

// A tree of schema nodes (tables, views, etc.). Lazy nodes load their children
// on first expansion via the C API.
// What flavor of SQL to generate from "New Script From Template".
enum TableScriptKind: String, CaseIterable, Identifiable {
    case select, insert, update, delete, createTable, dropTable,
         dropIndex, reindex
    var id: String { rawValue }
    var label: String {
        switch self {
        case .select:      return "SELECT"
        case .insert:      return "INSERT"
        case .update:      return "UPDATE"
        case .delete:      return "DELETE"
        case .createTable: return "CREATE"
        case .dropTable:   return "DROP"
        case .dropIndex:   return "DROP INDEX"
        case .reindex:     return "REINDEX"
        }
    }
}

struct SchemaTreeView: View {
    let connection: LiveConnection
    // Bumping this from the outside forces a full reload (e.g., after a new
    // table is created via NewTableSheet).
    var reloadToken: Int = 0
    var onSelectTable: (SchemaNode) -> Void
    /// Receives a fully-formed SQL snippet plus a friendly title; the parent
    /// opens it in a new query tab.
    var onNewScript: ((_ sql: String, _ title: String) -> Void)? = nil

    @State private var rootChildren: [SchemaNode] = []
    @State private var loaded = false
    @State private var expansionCache: [String: [SchemaNode]] = [:]

    var body: some View {
        List {
            Section("Schema") {
                if !loaded {
                    HStack { ProgressView().controlSize(.small); Text("Loading…") }
                        .foregroundStyle(.secondary)
                } else if rootChildren.isEmpty {
                    Text("Empty database").foregroundStyle(.secondary)
                } else {
                    ForEach(rootChildren) { folder in
                        SchemaNodeRow(node: folder,
                                      connection: connection,
                                      cache: $expansionCache,
                                      onSelectTable: onSelectTable,
                                      onNewScript: onNewScript)
                    }
                }
            }
        }
        .listStyle(.sidebar)
        .task(id: "\(connection.id)::\(reloadToken)") {
            loadInitial()
        }
    }

    private func loadInitial() {
        loaded = false
        if let root = connection.loadSchema(lazy: true) {
            rootChildren = root.children ?? []
        } else {
            rootChildren = []
        }
        loaded = true
    }
}

private struct SchemaNodeRow: View {
    let node: SchemaNode
    let connection: LiveConnection
    @Binding var cache: [String: [SchemaNode]]
    var onSelectTable: (SchemaNode) -> Void
    var onNewScript: ((_ sql: String, _ title: String) -> Void)?

    var body: some View {
        if let kids = effectiveChildren {
            DisclosureGroup {
                ForEach(kids) { kid in
                    SchemaNodeRow(node: kid,
                                  connection: connection,
                                  cache: $cache,
                                  onSelectTable: onSelectTable,
                                  onNewScript: onNewScript)
                }
            } label: {
                label.onTapGesture(count: 2) {
                    if node.kind == "table" || node.kind == "view" {
                        onSelectTable(node)
                    }
                }.contextMenu { contextMenu }
            }
            .onAppear { lazyLoadIfNeeded() }
        } else {
            label
                .onTapGesture(count: 2) {
                    if node.kind == "table" || node.kind == "view" {
                        onSelectTable(node)
                    }
                }
                .contextMenu { contextMenu }
        }
    }

    @ViewBuilder
    private var contextMenu: some View {
        switch node.kind {
        case "table":
            Button("SELECT * FROM \(node.name)") { onSelectTable(node) }
            Divider()
            Menu("New Script From Template") {
                Button("SELECT") { newScript(.select) }
                Button("INSERT") { newScript(.insert) }
                Button("UPDATE") { newScript(.update) }
                Button("DELETE") { newScript(.delete) }
                Divider()
                Button("CREATE TABLE") { newScript(.createTable) }
                Button("DROP TABLE")   { newScript(.dropTable) }
            }
        case "view":
            Button("SELECT * FROM \(node.name)") { onSelectTable(node) }
            Divider()
            Menu("New Script From Template") {
                Button("SELECT") { newScript(.select) }
                Button("DROP VIEW") { newScript(.dropTable) }
            }
        case "index":
            Menu("New Script From Template") {
                Button("DROP INDEX") { newScript(.dropIndex) }
                Button("REINDEX")    { newScript(.reindex) }
            }
        default:
            EmptyView()
        }
    }

    private func newScript(_ kind: TableScriptKind) {
        // For table/view scripts that need a column list, pull it from the
        // expansion cache or fetch on demand.
        var cols: [SchemaNode] = []
        if kind == .select || kind == .insert || kind == .update ||
           kind == .delete || kind == .createTable {
            cols = cache[node.id]?
                .filter { $0.kind == "column" }
                ?? (node.children?.filter { $0.kind == "column" } ?? [])
            if cols.isEmpty {
                let kids = connection.expand(node: node)
                cache[node.id] = kids
                cols = kids.filter { $0.kind == "column" }
            }
        }
        let sql = sqlScript(kind: kind, name: node.name, columns: cols)
        let title = "\(kind.label) \(node.name)"
        onNewScript?(sql, title)
    }

    private var effectiveChildren: [SchemaNode]? {
        if let cached = cache[node.id] { return cached }
        if let kids = node.children, !kids.isEmpty { return kids }
        if node.lazy == true { return [] }   // expandable but unloaded
        return nil
    }

    private func lazyLoadIfNeeded() {
        guard cache[node.id] == nil else { return }
        guard node.lazy == true else { return }
        let kids = connection.expand(node: node)
        cache[node.id] = kids
    }

    @ViewBuilder
    private var label: some View {
        HStack(spacing: 6) {
            Image(systemName: icon(for: node.kind))
                .foregroundStyle(color(for: node.kind))
                .frame(width: 16)
            Text(node.name)
            if let detail = node.detail, !detail.isEmpty {
                Text(detail)
                    .foregroundStyle(.secondary)
                    .font(.caption)
            }
            Spacer()
        }
    }

    private func icon(for kind: String) -> String {
        switch kind {
        case "table":    return "tablecells"
        case "view":     return "eye"
        case "index":    return "list.number"
        case "column":   return "rectangle.split.3x1"
        case "database": return "cylinder.split.1x2"
        case "folder":   return "folder"
        default:         return "circle.dotted"
        }
    }
    private func color(for kind: String) -> Color {
        switch kind {
        case "table":    return .green
        case "view":     return .blue
        case "index":    return .orange
        case "column":   return .secondary
        case "database": return .purple
        default:         return .secondary
        }
    }
}

// MARK: - Script generator

/// Render a SQL snippet for the given script kind. We use double-quoted
/// identifiers (ANSI, accepted by SQLite/Postgres/DuckDB; MySQL accepts them
/// when ANSI_QUOTES is set or treats them as string literals otherwise — the
/// user can switch to backticks if they hit that). The column list comes
/// from the schema-tree cache so type information is best-effort.
fileprivate func sqlScript(kind: TableScriptKind,
                            name: String,
                            columns: [SchemaNode]) -> String {
    let qIdent: (String) -> String = { n in
        "\"" + n.replacingOccurrences(of: "\"", with: "\"\"") + "\""
    }
    let qName = qIdent(name)
    let cols = columns.map { qIdent($0.name) }

    switch kind {
    case .select:
        if cols.isEmpty {
            return "-- SELECT all columns from \(name)\nSELECT *\nFROM \(qName);\n"
        }
        return "-- SELECT specific columns from \(name)\nSELECT " +
               cols.joined(separator: ", ") + "\nFROM \(qName);\n"

    case .insert:
        if cols.isEmpty {
            return "-- INSERT into \(name)\n" +
                   "INSERT INTO \(qName) (column1, column2)\nVALUES (?, ?);\n"
        }
        let colList = cols.joined(separator: ", ")
        let phs = Array(repeating: "?", count: cols.count).joined(separator: ", ")
        return "-- INSERT into \(name)\n" +
               "INSERT INTO \(qName) (\(colList))\nVALUES (\(phs));\n"

    case .update:
        if cols.isEmpty {
            return "-- UPDATE \(name)\nUPDATE \(qName)\nSET column1 = ?\nWHERE <conditions>;\n"
        }
        let assigns = cols.map { "  \($0) = ?" }.joined(separator: ",\n")
        return "-- UPDATE \(name)\n" +
               "UPDATE \(qName)\nSET\n\(assigns)\nWHERE <conditions>;\n"

    case .delete:
        return "-- DELETE from \(name)\nDELETE FROM \(qName)\nWHERE <conditions>;\n"

    case .createTable:
        if columns.isEmpty {
            return "-- CREATE \(name)\nCREATE TABLE \(qName) (\n  id INTEGER\n);\n"
        }
        let defs = columns.map { col -> String in
            var t = col.detail ?? ""
            for tag in [" PK", " NOT NULL"] {
                if t.hasSuffix(tag) { t.removeLast(tag.count) }
            }
            t = t.trimmingCharacters(in: .whitespaces)
            if t.isEmpty { t = "TEXT" }
            return "  \(qIdent(col.name)) \(t)"
        }.joined(separator: ",\n")
        return "-- CREATE \(name)\nCREATE TABLE \(qName) (\n\(defs)\n);\n"

    case .dropTable:
        return "-- DROP \(name)\nDROP TABLE \(qName);\n"

    case .dropIndex:
        return "-- DROP INDEX \(name)\nDROP INDEX \(qName);\n"

    case .reindex:
        // Postgres + SQLite both support REINDEX <name>; MySQL doesn't but
        // emits a clearer error than alternatives.
        return "-- REINDEX \(name)\nREINDEX \(qName);\n"
    }
}
