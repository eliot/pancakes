import SwiftUI

struct ConnectionsList: View {
    @ObservedObject var store: ConnectionStore
    @Binding var selection: String?
    var onEdit: (ConnectionProfile) -> Void
    // Right-aligned (+) menu in the section header. The parent owns the
    // actions (it has access to ConnectionStore + the sheet bindings) so we
    // just take callbacks here.
    var onConnectExisting: () -> Void
    var onCreateSQLite: () -> Void
    var onOpenLakehouse: () -> Void

    var body: some View {
        List(selection: $selection) {
            Section {
                connectionRows
            } header: {
                HStack {
                    Text("Connections")
                    Spacer()
                    Menu {
                        Button("Connect to Existing Database…",
                                action: onConnectExisting)
                            .keyboardShortcut("n", modifiers: [.command])
                        Button("Create New SQLite Database…",
                                action: onCreateSQLite)
                            .keyboardShortcut("n", modifiers: [.command, .shift])
                        Divider()
                        Button("Open Parquet / Delta / Iceberg…",
                                action: onOpenLakehouse)
                            .keyboardShortcut("o", modifiers: [.command, .shift])
                    } label: {
                        Image(systemName: "plus")
                            .font(.system(size: 11, weight: .semibold))
                    }
                    .menuStyle(.borderlessButton)
                    .menuIndicator(.hidden)
                    .fixedSize()
                    .help("Add connection")
                }
            }
        }
        .listStyle(.sidebar)
    }

    @ViewBuilder
    private var connectionRows: some View {
                if store.profiles.isEmpty {
                    Text("No saved connections")
                        .foregroundStyle(.secondary)
                        .font(.callout)
                }
                ForEach(store.profiles) { profile in
                    HStack {
                        Image(systemName: icon(for: profile.driver))
                            .foregroundStyle(color(for: profile.driver))
                        VStack(alignment: .leading, spacing: 2) {
                            Text(profile.name)
                                .font(.body)
                            Text(subtitle(for: profile))
                                .font(.caption)
                                .foregroundStyle(.secondary)
                                .lineLimit(1)
                        }
                        Spacer()
                        if store.openConnections[profile.id] != nil {
                            Image(systemName: "circle.fill")
                                .font(.system(size: 7))
                                .foregroundStyle(.green)
                        }
                    }
                    .tag(profile.id)
                    .contextMenu {
                        Button("Edit…") { onEdit(profile) }
                        if store.openConnections[profile.id] != nil {
                            Button("Disconnect") {
                                store.close(profile.id)
                            }
                        }
                        Divider()
                        Button("Delete", role: .destructive) {
                            store.delete(profile.id)
                            if selection == profile.id { selection = nil }
                        }
                    }
                }
    }

    private func icon(for kind: DriverKind) -> String {
        switch kind {
        case .sqlite:   return "cylinder.split.1x2"
        case .postgres: return "cylinder"
        case .mysql:    return "externaldrive.connected.to.line.below"
        case .duckdb:   return "shippingbox.fill"
        }
    }

    private func color(for kind: DriverKind) -> Color {
        switch kind {
        case .sqlite:   return .blue
        case .postgres: return .indigo
        case .mysql:    return .orange
        case .duckdb:   return .yellow
        }
    }

    private func subtitle(for profile: ConnectionProfile) -> String {
        switch profile.driver {
        case .sqlite:
            return profile.database.isEmpty ? "(no path)"
                                            : (profile.database as NSString).lastPathComponent
        case .postgres, .mysql:
            let host = profile.host.isEmpty ? "localhost" : profile.host
            let port = profile.port == 0 ? "" : ":\(profile.port)"
            let db   = profile.database.isEmpty ? "" : "/\(profile.database)"
            return "\(host)\(port)\(db)"
        case .duckdb:
            // Surface the lakehouse path if there is one; otherwise the file
            // path or :memory: marker.
            for k in ["attach_parquet", "attach_delta", "attach_iceberg"] {
                if let v = profile.options[k], !v.isEmpty {
                    return (v as NSString).lastPathComponent
                }
            }
            return profile.database.isEmpty || profile.database == ":memory:"
                ? "in-memory" : (profile.database as NSString).lastPathComponent
        }
    }
}
