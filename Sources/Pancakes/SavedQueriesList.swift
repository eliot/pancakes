import SwiftUI

// Sidebar section listing saved queries for the active connection (plus
// global ones). Click to open in a new tab; right-click to rename / delete.
struct SavedQueriesList: View {
    let queries: [SavedQuery]
    var onOpen: (SavedQuery) -> Void
    var onDelete: (SavedQuery) -> Void

    var body: some View {
        List {
            Section("Saved Queries") {
                ForEach(queries) { q in
                    Button {
                        onOpen(q)
                    } label: {
                        HStack(spacing: 6) {
                            Image(systemName: "bookmark.fill")
                                .foregroundStyle(.tint)
                                .font(.caption)
                            VStack(alignment: .leading, spacing: 1) {
                                Text(q.name)
                                    .lineLimit(1)
                                Text(firstLine(of: q.sql))
                                    .font(.caption2)
                                    .foregroundStyle(.secondary)
                                    .lineLimit(1)
                            }
                            Spacer(minLength: 0)
                        }
                    }
                    .buttonStyle(.plain)
                    .contextMenu {
                        Button("Open") { onOpen(q) }
                        Divider()
                        Button("Delete", role: .destructive) { onDelete(q) }
                    }
                }
            }
        }
        .listStyle(.sidebar)
        .frame(maxHeight: queries.count <= 4
                          ? CGFloat(queries.count) * 36 + 36
                          : 220)
    }

    private func firstLine(of sql: String) -> String {
        let line = sql
            .split(whereSeparator: { $0 == "\n" })
            .first(where: { !$0.trimmingCharacters(in: .whitespaces).isEmpty })
            .map(String.init)
            ?? ""
        return line.trimmingCharacters(in: .whitespacesAndNewlines)
    }
}
