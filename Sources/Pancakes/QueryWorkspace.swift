import SwiftUI

struct QueryTab: Identifiable, Equatable {
    let id: UUID
    var title: String
    var sql: String
    var result: QueryResult?
    // If this tab was loaded from / saved as a SavedQuery, its id is stored
    // here so subsequent ⌘S calls update the same record instead of creating
    // a duplicate.
    var savedQueryID: String? = nil

    // Per-tab execution journal. Newest entry is appended last; the UI
    // reverses for display.
    var log: [QueryLogEntry] = []
    // True while a query is in flight against this tab's connection. Bound
    // through the editor pane to gate the Run button and show a spinner.
    var isRunning: Bool = false

    init(id: UUID = UUID(), title: String, sql: String = defaultSQL,
         savedQueryID: String? = nil) {
        self.id = id
        self.title = title
        self.sql = sql
        self.savedQueryID = savedQueryID
    }

    static func == (a: QueryTab, b: QueryTab) -> Bool { a.id == b.id }
}

// One record per executed query. We keep a small struct rather than reusing
// QueryResult so finished entries don't pin the C-side cell memory alive.
struct QueryLogEntry: Identifiable, Equatable {
    let id = UUID()
    let time: Date
    let sql: String
    let error: String
    let rowCount: Int
    let columnCount: Int
    let rowsAffected: Int64
    let elapsedMs: Double

    var ok: Bool { error.isEmpty }
}

private let defaultSQL = """
-- Welcome to Pancakes.
-- Pick a connection in the toolbar, then write SQL here and press ⌘↩ to run.

SELECT 'pancakes' AS app, 1 AS version;
"""

struct QueryWorkspace: View {
    @Binding var tabs: [QueryTab]
    @Binding var activeTabID: UUID?
    var connection: LiveConnection?

    var body: some View {
        VStack(spacing: 0) {
            tabBar
            Divider()
            if let idx = activeIndex {
                QueryEditorPane(
                    tab: $tabs[idx],
                    connection: connection
                )
            } else {
                ContentUnavailableView("No active tab",
                                        systemImage: "doc.text",
                                        description: Text("Open a query tab to start."))
            }
        }
    }

    private var activeIndex: Int? {
        guard let id = activeTabID else { return tabs.indices.first }
        return tabs.firstIndex(where: { $0.id == id })
    }

    @ViewBuilder
    private var tabBar: some View {
        ScrollView(.horizontal, showsIndicators: false) {
            HStack(spacing: 4) {
                ForEach(tabs) { tab in
                    let isActive = tab.id == activeTabID
                    HStack(spacing: 6) {
                        Image(systemName: "doc.text")
                            .font(.system(size: 11))
                            .foregroundStyle(.secondary)
                        Text(tab.title)
                            .lineLimit(1)
                        Button {
                            close(tab.id)
                        } label: {
                            Image(systemName: "xmark")
                                .font(.system(size: 9, weight: .bold))
                        }
                        .buttonStyle(.plain)
                        .opacity(isActive ? 0.8 : 0.4)
                    }
                    .padding(.horizontal, 12)
                    .padding(.vertical, 6)
                    .background(
                        RoundedRectangle(cornerRadius: 6)
                            .fill(isActive ? Color.accentColor.opacity(0.18)
                                           : Color.gray.opacity(0.08))
                    )
                    .contentShape(Rectangle())
                    .onTapGesture { activeTabID = tab.id }
                }
                Button {
                    addTab()
                } label: {
                    Image(systemName: "plus")
                        .font(.system(size: 12))
                }
                .buttonStyle(.plain)
                .padding(.horizontal, 8)
            }
            .padding(.horizontal, 8)
            .padding(.vertical, 4)
        }
        .background(.ultraThinMaterial)
    }

    private func close(_ id: UUID) {
        guard let idx = tabs.firstIndex(where: { $0.id == id }) else { return }
        tabs.remove(at: idx)
        if activeTabID == id {
            activeTabID = tabs.first?.id
        }
        if tabs.isEmpty {
            // Always keep at least one.
            let new = QueryTab(title: "Query 1")
            tabs.append(new)
            activeTabID = new.id
        }
    }

    private func addTab() {
        let new = QueryTab(title: "Query \(tabs.count + 1)")
        tabs.append(new)
        activeTabID = new.id
    }
}

struct QueryEditorPane: View {
    @Binding var tab: QueryTab
    var connection: LiveConnection?

    @State private var splitFraction: CGFloat = 0.55
    @State private var showLog: Bool = false

    var body: some View {
        GeometryReader { geo in
            VStack(spacing: 0) {
                SQLEditor(text: $tab.sql, onRun: run)
                    .frame(height: max(120, geo.size.height * splitFraction))
                Divider()
                    .background(Color.gray.opacity(0.2))
                    .gesture(
                        DragGesture()
                            .onChanged { v in
                                let f = (geo.size.height * splitFraction + v.translation.height)
                                          / geo.size.height
                                splitFraction = min(0.85, max(0.15, f))
                            }
                    )
                    .onHover { hovering in
                        if hovering { NSCursor.resizeUpDown.push() } else { NSCursor.pop() }
                    }
                ZStack {
                    ResultsTable(result: tab.result)
                        .frame(maxHeight: .infinity)
                    if tab.isRunning {
                        // While the query is in flight we drape the results
                        // with a translucent overlay so the user has a clear
                        // visual cue that something's happening.
                        RunningOverlay()
                            .transition(.opacity)
                    }
                }
                LogPane(log: tab.log,
                        isRunning: tab.isRunning,
                        showLog: $showLog)
                ResultsStatusBar(result: tab.result, isRunning: tab.isRunning)
            }
            .animation(.easeInOut(duration: 0.15), value: tab.isRunning)
        }
        .onReceive(NotificationCenter.default.publisher(for: .runStatement)) { _ in
            run()
        }
    }

    private func run() {
        guard let conn = connection else { return }
        guard !tab.isRunning else { return }    // already running; ignore
        let sql = currentStatement(in: tab.sql)
        guard !sql.isEmpty else { return }

        tab.isRunning = true
        let started = Date()

        // Off-main execution so the UI stays responsive on slow queries.
        // LiveConnection is @unchecked Sendable — we're running one query
        // per connection at a time (gated by the isRunning flag above).
        Task {
            let result = await Task.detached(priority: .userInitiated) {
                conn.execute(sql)
            }.value

            let entry = QueryLogEntry(
                time: started,
                sql: sql,
                error: result.error,
                rowCount: result.rowCount,
                columnCount: result.columns.count,
                rowsAffected: result.rowsAffected,
                elapsedMs: result.elapsedMs
            )
            tab.result = result
            tab.log.append(entry)
            tab.isRunning = false

            // Auto-pop the log if we got an error, so the user sees it
            // without having to click the chevron.
            if !entry.ok { showLog = true }
        }
    }

    /// Selects the SQL statement at the caret. We don't have caret info here
    /// so we run the entire buffer; future iterations could honor a real
    /// selection. For now: split on `;` and run the longest non-empty piece.
    private func currentStatement(in sql: String) -> String {
        let trimmed = sql.trimmingCharacters(in: .whitespacesAndNewlines)
        return trimmed
    }
}

// MARK: - Running overlay + log pane

private struct RunningOverlay: View {
    var body: some View {
        ZStack {
            Color(NSColor.windowBackgroundColor).opacity(0.55)
            HStack(spacing: 10) {
                ProgressView().controlSize(.small)
                Text("Running query…")
                    .font(.callout)
                    .foregroundStyle(.secondary)
            }
            .padding(.horizontal, 14)
            .padding(.vertical, 8)
            .background(.regularMaterial,
                        in: RoundedRectangle(cornerRadius: 8))
        }
        .frame(maxWidth: .infinity, maxHeight: .infinity)
        .allowsHitTesting(false)
    }
}

private struct LogPane: View {
    let log: [QueryLogEntry]
    let isRunning: Bool
    @Binding var showLog: Bool

    private static let timeFormatter: DateFormatter = {
        let f = DateFormatter()
        f.dateFormat = "HH:mm:ss"
        return f
    }()

    var body: some View {
        VStack(spacing: 0) {
            header
            if showLog && !log.isEmpty {
                Divider()
                ScrollView {
                    LazyVStack(alignment: .leading, spacing: 0) {
                        ForEach(log.reversed()) { entry in
                            row(entry).padding(.vertical, 3)
                            Divider().opacity(0.4)
                        }
                    }
                    .padding(.horizontal, 10)
                    .padding(.vertical, 4)
                }
                .frame(maxHeight: 160)
            }
        }
        .background(.thinMaterial)
    }

    @ViewBuilder
    private var header: some View {
        HStack(spacing: 6) {
            if isRunning {
                ProgressView().controlSize(.small)
            }
            Image(systemName: showLog ? "chevron.down" : "chevron.right")
                .font(.system(size: 9, weight: .bold))
                .foregroundStyle(.secondary)
            Text("Log")
                .font(.caption.bold())
            if !log.isEmpty {
                Text("\(log.count) \(log.count == 1 ? "run" : "runs")")
                    .font(.caption)
                    .foregroundStyle(.secondary)
            }
            Spacer()
            // Latest single-line summary even when collapsed.
            if let last = log.last {
                summary(last)
                    .font(.caption)
                    .foregroundStyle(.secondary)
                    .lineLimit(1)
                    .truncationMode(.middle)
            }
        }
        .padding(.horizontal, 10)
        .padding(.vertical, 5)
        .contentShape(Rectangle())
        .onTapGesture {
            withAnimation(.easeInOut(duration: 0.15)) { showLog.toggle() }
        }
    }

    @ViewBuilder
    private func row(_ entry: QueryLogEntry) -> some View {
        HStack(alignment: .top, spacing: 8) {
            Text(LogPane.timeFormatter.string(from: entry.time))
                .font(.system(size: 11, design: .monospaced))
                .foregroundStyle(.tertiary)
                .frame(width: 60, alignment: .leading)
            Image(systemName: entry.ok ? "checkmark.circle.fill"
                                       : "exclamationmark.triangle.fill")
                .foregroundStyle(entry.ok ? .green : .red)
                .font(.caption)
                .frame(width: 16)
            VStack(alignment: .leading, spacing: 1) {
                summary(entry).font(.caption)
                Text(firstLine(of: entry.sql))
                    .font(.system(size: 11, design: .monospaced))
                    .foregroundStyle(.secondary)
                    .lineLimit(1)
                    .truncationMode(.tail)
            }
            Spacer()
        }
    }

    @ViewBuilder
    private func summary(_ entry: QueryLogEntry) -> some View {
        if !entry.ok {
            Text(entry.error)
                .foregroundStyle(.red)
        } else if entry.columnCount == 0 {
            Text("OK • \(entry.rowsAffected) rows affected • " +
                 String(format: "%.1f ms", entry.elapsedMs))
        } else {
            Text("\(entry.rowCount) row\(entry.rowCount == 1 ? "" : "s") • " +
                 String(format: "%.1f ms", entry.elapsedMs))
        }
    }

    private func firstLine(of s: String) -> String {
        s.split(whereSeparator: { $0 == "\n" })
            .first(where: { !$0.trimmingCharacters(in: .whitespaces).isEmpty })
            .map { String($0).trimmingCharacters(in: .whitespacesAndNewlines) }
            ?? s.trimmingCharacters(in: .whitespacesAndNewlines)
    }
}
