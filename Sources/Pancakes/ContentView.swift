import SwiftUI
import AppKit
import UniformTypeIdentifiers
import PancakesCore

struct ContentView: View {
    @StateObject private var store = ConnectionStore()
    @StateObject private var queryStore = QueryStore()
    @StateObject private var services = LocalServicesController()
    @State private var selectedProfileID: String? = nil
    @State private var showingNewConnectionSheet = false
    @State private var editingProfile: ConnectionProfile? = nil
    @State private var queryTabs: [QueryTab] = [QueryTab(title: "Query 1")]
    @State private var activeTabID: UUID?
    @State private var showingDiagram = false
    @State private var showingSaveSheet = false
    @State private var saveSheetInitial = ""
    @State private var showingNewTable = false
    @State private var schemaReloadToken = 0
    @State private var sidebarTab: SidebarTab = .connections

    enum SidebarTab: String, Hashable, CaseIterable {
        case connections = "Connections"
        case servers     = "Servers"
    }

    var selectedProfile: ConnectionProfile? {
        guard let id = selectedProfileID else { return nil }
        return store.profiles.first(where: { $0.id == id })
    }

    var liveConnection: LiveConnection? {
        guard let p = selectedProfile else { return nil }
        return store.openConnections[p.id]
    }

    var activeTabIsRunning: Bool {
        guard let id = activeTabID,
              let tab = queryTabs.first(where: { $0.id == id })
        else { return false }
        return tab.isRunning
    }

    var body: some View {
        NavigationSplitView {
            sidebar
                .navigationSplitViewColumnWidth(min: 220, ideal: 260, max: 380)
        } detail: {
            detail
        }
        .toolbar { toolbarContent }
        .sheet(isPresented: $showingDiagram) {
            DiagramView(connection: liveConnection,
                        onDismiss: { showingDiagram = false })
        }
        .sheet(isPresented: $showingNewTable) {
            if let live = liveConnection, let profile = selectedProfile {
                NewTableSheet(
                    connection: live,
                    driver: profile.driver,
                    onSaved: { name in
                        showingNewTable = false
                        schemaReloadToken += 1
                        // Drop a sensible default query into the active tab.
                        if let idx = queryTabs.firstIndex(where: { $0.id == activeTabID }) {
                            queryTabs[idx].sql =
                                "SELECT * FROM \"\(name)\" LIMIT 100;"
                        }
                    },
                    onCancel: { showingNewTable = false }
                )
            } else {
                EmptyView()
            }
        }
        .sheet(isPresented: $showingSaveSheet) {
            SaveQuerySheet(
                initialName: saveSheetInitial,
                scopeLabel: selectedProfile.map { "Will be associated with \($0.name)" }
                            ?? "Will be saved globally",
                onSave: { name in
                    showingSaveSheet = false
                    saveCurrentTabAsQuery(name: name)
                },
                onCancel: { showingSaveSheet = false }
            )
        }
        .onReceive(NotificationCenter.default.publisher(for: .saveQuery)) { _ in
            showSaveSheetForActiveTab()
        }
        .sheet(isPresented: $showingNewConnectionSheet) {
            ConnectionEditor(
                profile: editingProfile ?? .defaultSQLite(),
                onSave: { saved in
                    if let savedProfile = store.save(saved) {
                        selectedProfileID = savedProfile.id
                        _ = store.open(savedProfile)
                    }
                    showingNewConnectionSheet = false
                    editingProfile = nil
                },
                onCancel: {
                    showingNewConnectionSheet = false
                    editingProfile = nil
                }
            )
        }
        .onAppear {
            if activeTabID == nil { activeTabID = queryTabs.first?.id }
        }
        .onReceive(NotificationCenter.default.publisher(for: .newConnection)) { _ in
            editingProfile = nil
            showingNewConnectionSheet = true
        }
        .onReceive(NotificationCenter.default.publisher(for: .createSQLite)) { _ in
            createNewSQLiteDatabase()
        }
        .onReceive(NotificationCenter.default.publisher(for: .openLakehouse)) { _ in
            openLakehousePicker()
        }
        .onReceive(NotificationCenter.default.publisher(for: .newQueryTab)) { _ in
            let tab = QueryTab(title: "Query \(queryTabs.count + 1)")
            queryTabs.append(tab)
            activeTabID = tab.id
        }
    }

    // MARK: - Sidebar

    @ViewBuilder
    private var sidebar: some View {
        VStack(spacing: 0) {
            // Segmented picker that swaps the upper-half content. The schema
            // tree (when a connection is open) always sits underneath.
            Picker("", selection: $sidebarTab) {
                ForEach(SidebarTab.allCases, id: \.self) { t in
                    Text(t.rawValue).tag(t)
                }
            }
            .pickerStyle(.segmented)
            .labelsHidden()
            .padding(.horizontal, 8)
            .padding(.top, 8)
            .padding(.bottom, 4)

            Group {
                switch sidebarTab {
                case .connections:
                    ConnectionsList(
                        store: store,
                        selection: $selectedProfileID,
                        onEdit: { profile in
                            editingProfile = profile
                            showingNewConnectionSheet = true
                        },
                        onConnectExisting: {
                            editingProfile = nil
                            showingNewConnectionSheet = true
                        },
                        onCreateSQLite: { createNewSQLiteDatabase() },
                        onOpenLakehouse: { openLakehousePicker() }
                    )
                case .servers:
                    ScrollView {
                        LocalServicesPanel(controller: services) { profile in
                            store.reload()
                            selectedProfileID = profile.id
                            _ = store.open(profile)
                            // After connecting to a started server, jump
                            // back to the Connections tab so the user sees
                            // their schema tree below.
                            sidebarTab = .connections
                        }
                    }
                }
            }
            .frame(maxHeight: .infinity)

            Divider()
            if !queryStore.queries(for: selectedProfileID).isEmpty {
                SavedQueriesList(
                    queries: queryStore.queries(for: selectedProfileID),
                    onOpen: { openSavedQuery($0) },
                    onDelete: { queryStore.delete($0.id) }
                )
                Divider()
            }
            if let live = liveConnection {
                schemaHeader
                SchemaTreeView(connection: live,
                               reloadToken: schemaReloadToken,
                               onSelectTable: { selection in
                                   insertSelectQuery(for: selection)
                               },
                               onNewScript: { sql, title in
                                   openTemplateScript(sql: sql, title: title)
                               })
            } else if let profile = selectedProfile {
                VStack {
                    Spacer()
                    Button("Connect") {
                        _ = store.open(profile)
                    }
                    .buttonStyle(.borderedProminent)
                    Spacer()
                }
            } else {
                VStack {
                    Spacer()
                    Text("No connection selected")
                        .foregroundStyle(.secondary)
                    Spacer()
                }
            }
        }
        .background(.regularMaterial)
    }

    // MARK: - Detail

    @ViewBuilder
    private var detail: some View {
        if queryTabs.isEmpty {
            ContentUnavailableView("Open a query tab",
                                    systemImage: "doc.text.magnifyingglass",
                                    description: Text("Use ⌘T to open a new query tab."))
        } else {
            QueryWorkspace(
                tabs: $queryTabs,
                activeTabID: $activeTabID,
                connection: liveConnection
            )
        }
    }

    // MARK: - Schema header (with New… menu)

    @ViewBuilder
    private var schemaHeader: some View {
        HStack(spacing: 6) {
            Menu {
                Button {
                    showingNewTable = true
                } label: {
                    Label("New Table…", systemImage: "tablecells.badge.ellipsis")
                }
                Divider()
                Button {
                    insertSnippet("CREATE VIEW \"new_view\" AS\nSELECT 1;\n")
                } label: {
                    Label("New View (in editor)", systemImage: "eye")
                }
                Button {
                    insertSnippet("CREATE INDEX \"idx_name\" ON \"table_name\" (column);\n")
                } label: {
                    Label("New Index (in editor)", systemImage: "list.number")
                }
            } label: {
                Label("New…", systemImage: "plus.circle")
                    .labelStyle(.titleAndIcon)
                    .font(.caption)
            }
            .menuStyle(.borderlessButton)
            .controlSize(.small)
            .fixedSize()

            Spacer()

            Button {
                schemaReloadToken += 1
            } label: {
                Image(systemName: "arrow.clockwise")
                    .font(.caption)
            }
            .buttonStyle(.borderless)
            .help("Refresh schema")
        }
        .padding(.horizontal, 10)
        .padding(.top, 6)
        .padding(.bottom, 2)
    }

    // MARK: - Toolbar

    @ToolbarContentBuilder
    private var toolbarContent: some ToolbarContent {
        ToolbarItem {
            Button {
                let tab = QueryTab(title: "Query \(queryTabs.count + 1)")
                queryTabs.append(tab)
                activeTabID = tab.id
            } label: {
                Label("New Query", systemImage: "doc.badge.plus")
            }
            .help("New query tab (⌘T)")
        }
        ToolbarItem(placement: .principal) {
            connectionPicker
        }
        ToolbarItem {
            Button {
                NotificationCenter.default.post(name: .saveQuery, object: nil)
            } label: {
                Label("Save Query", systemImage: "bookmark")
            }
            .keyboardShortcut("s", modifiers: [.command])
            .disabled(activeTabID == nil)
            .help("Save query (⌘S)")
        }
        ToolbarItem {
            Button {
                showingDiagram = true
            } label: {
                Label("Diagram", systemImage: "square.grid.3x3.topleft.filled")
            }
            .keyboardShortcut("d", modifiers: [.command])
            .disabled(liveConnection == nil)
            .help("Show database diagram (⌘D)")
        }
        ToolbarItem(placement: .primaryAction) {
            Button {
                NotificationCenter.default.post(name: .runStatement, object: nil)
            } label: {
                if activeTabIsRunning {
                    Label {
                        Text("Running…")
                    } icon: {
                        ProgressView().controlSize(.small)
                    }
                } else {
                    Label("Run", systemImage: "play.fill")
                }
            }
            .keyboardShortcut(.return, modifiers: [.command])
            .disabled(liveConnection == nil || activeTabIsRunning)
            .help("Run statement (⌘↩)")
        }
    }

    private var connectionPicker: some View {
        Menu {
            if store.profiles.isEmpty {
                Text("No saved connections")
            } else {
                ForEach(store.profiles) { p in
                    Button {
                        selectedProfileID = p.id
                        _ = store.open(p)
                    } label: {
                        if p.id == selectedProfileID {
                            Label(p.name, systemImage: "checkmark")
                        } else {
                            Text(p.name)
                        }
                    }
                }
            }
            Divider()
            Button("New Connection…") {
                editingProfile = nil
                showingNewConnectionSheet = true
            }
        } label: {
            HStack(spacing: 6) {
                Image(systemName: liveConnection != nil
                                  ? "circle.fill"
                                  : "circle")
                    .font(.system(size: 8))
                    .foregroundStyle(liveConnection != nil ? .green : .secondary)
                Text(selectedProfile?.name ?? "Choose connection")
                    .lineLimit(1)
            }
        }
        .menuStyle(.borderlessButton)
        .frame(minWidth: 200)
    }

    // MARK: - Helpers

    // MARK: - Lakehouse opener

    private func openLakehousePicker() {
        let panel = NSOpenPanel()
        panel.title = "Open Parquet / Delta / Iceberg"
        panel.message = "Select a .parquet file or a folder containing one of:\n" +
                        "• .parquet files (Parquet)\n" +
                        "• a _delta_log/ subfolder (Delta Lake)\n" +
                        "• a metadata/ folder with v*.metadata.json (Iceberg)"
        panel.canChooseFiles = true
        panel.canChooseDirectories = true
        panel.allowsMultipleSelection = false
        guard panel.runModal() == .OK, let url = panel.url else { return }

        let path = url.path(percentEncoded: false)
        guard let format = sniffLakehouseFormat(at: url) else {
            let alert = NSAlert()
            alert.messageText = "Unrecognized format"
            alert.informativeText =
                "I couldn't detect Parquet, Delta, or Iceberg at:\n\(path)"
            alert.alertStyle = .warning
            alert.runModal()
            return
        }

        guard let cstr = pc_open_lakehouse(format, path) else {
            let err = String(cString: pc_last_error())
            let alert = NSAlert()
            alert.messageText = "Couldn't open lakehouse"
            alert.informativeText = err
            alert.runModal()
            return
        }
        defer { pc_free_string(cstr) }
        let json = String(cString: cstr)
        guard let profile = try? JSONDecoder().decode(
                ConnectionProfile.self, from: Data(json.utf8)) else { return }
        store.reload()
        selectedProfileID = profile.id
        _ = store.open(profile)
    }

    /// Returns "parquet" / "delta" / "iceberg" based on the contents of
    /// the URL, or nil if nothing matched.
    private func sniffLakehouseFormat(at url: URL) -> String? {
        let fm = FileManager.default
        var isDir: ObjCBool = false
        guard fm.fileExists(atPath: url.path, isDirectory: &isDir) else {
            return nil
        }

        if !isDir.boolValue {
            return url.pathExtension.lowercased() == "parquet" ? "parquet" : nil
        }

        // Delta first (cheapest check) — `_delta_log/` directly under the
        // chosen folder.
        if fm.fileExists(atPath: url.appendingPathComponent("_delta_log").path) {
            return "delta"
        }
        // Iceberg — `metadata/v*.metadata.json` or `metadata/version-hint.text`.
        let metadataDir = url.appendingPathComponent("metadata")
        if fm.fileExists(atPath: metadataDir.path) {
            if let entries = try? fm.contentsOfDirectory(atPath: metadataDir.path) {
                for e in entries {
                    if e.hasSuffix(".metadata.json") || e == "version-hint.text" {
                        return "iceberg"
                    }
                }
            }
        }
        // Parquet — any *.parquet immediately inside.
        if let entries = try? fm.contentsOfDirectory(atPath: url.path) {
            if entries.contains(where: { $0.hasSuffix(".parquet") }) {
                return "parquet"
            }
        }
        return nil
    }

    private func createNewSQLiteDatabase() {
        // Auto-name into the Pancakes-managed databases folder. No save panel,
        // no overwrite risk — a fresh "Untitled[ N].db" lands in
        // ~/Library/Application Support/Pancakes/databases/.
        let dir = ConnectionStore.databasesDir()
        let url = ConnectionStore.uniquePath(in: dir, base: "Untitled", ext: "db")

        if let err = ConnectionStore.createSQLite(at: url.path(percentEncoded: false)) {
            let alert = NSAlert()
            alert.messageText = "Couldn't create database"
            alert.informativeText = err
            alert.alertStyle = .warning
            alert.runModal()
            return
        }

        var profile = ConnectionProfile.defaultSQLite()
        profile.name = url.deletingPathExtension().lastPathComponent
        profile.database = url.path(percentEncoded: false)
        if let saved = store.save(profile) {
            selectedProfileID = saved.id
            _ = store.open(saved)
        }
    }

    private func insertSelectQuery(for node: SchemaNode) {
        guard node.kind == "table" || node.kind == "view" else { return }
        guard activeTabID != nil else { return }
        let sql = "SELECT * FROM \"\(node.name)\" LIMIT 100;"
        if let idx = queryTabs.firstIndex(where: { $0.id == activeTabID }) {
            queryTabs[idx].sql = sql
        }
    }

    private func openTemplateScript(sql: String, title: String) {
        let tab = QueryTab(title: title, sql: sql)
        queryTabs.append(tab)
        activeTabID = tab.id
    }

    private func insertSnippet(_ sql: String) {
        guard let idx = queryTabs.firstIndex(where: { $0.id == activeTabID }) else { return }
        let current = queryTabs[idx].sql
        let trimmed = current.trimmingCharacters(in: .whitespacesAndNewlines)
        // Don't clobber user input — but if the tab is still showing the
        // welcome boilerplate, replace it outright.
        let isBoilerplate = trimmed.hasPrefix("-- Welcome to Pancakes")
        if trimmed.isEmpty || isBoilerplate {
            queryTabs[idx].sql = sql
        } else {
            queryTabs[idx].sql = current + "\n\n" + sql
        }
    }

    // MARK: - Saved queries

    private func showSaveSheetForActiveTab() {
        guard let idx = queryTabs.firstIndex(where: { $0.id == activeTabID }) else { return }
        let tab = queryTabs[idx]
        // Use the tab title as initial name unless it's the auto-generated
        // "Query N" — in that case suggest the first non-blank line of SQL.
        let auto = tab.title.range(of: #"^Query \d+$"#, options: .regularExpression) != nil
        let suggestion: String
        if !auto {
            suggestion = tab.title
        } else {
            let firstLine = tab.sql.split(whereSeparator: { $0 == "\n" })
                .first(where: { !$0.trimmingCharacters(in: .whitespaces).isEmpty })
                ?? ""
            suggestion = String(firstLine.prefix(60))
                .trimmingCharacters(in: .whitespacesAndNewlines)
        }
        saveSheetInitial = suggestion
        showingSaveSheet = true
    }

    private func saveCurrentTabAsQuery(name: String) {
        guard let idx = queryTabs.firstIndex(where: { $0.id == activeTabID }) else { return }
        var q = SavedQuery()
        q.id = queryTabs[idx].savedQueryID ?? ""
        q.name = name
        q.sql = queryTabs[idx].sql
        q.connection_id = selectedProfileID ?? ""
        if let saved = queryStore.save(q) {
            queryTabs[idx].savedQueryID = saved.id
            queryTabs[idx].title = saved.name
        }
    }

    private func openSavedQuery(_ q: SavedQuery) {
        // Open in a new tab so we never destroy work.
        let tab = QueryTab(title: q.name, sql: q.sql, savedQueryID: q.id)
        queryTabs.append(tab)
        activeTabID = tab.id
    }
}
