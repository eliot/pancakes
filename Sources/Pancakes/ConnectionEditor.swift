import SwiftUI
import AppKit
import UniformTypeIdentifiers

struct ConnectionEditor: View {
    @State var profile: ConnectionProfile
    var onSave: (ConnectionProfile) -> Void
    var onCancel: () -> Void

    @State private var status: (String, Bool)? = nil   // (msg, isError)
    @State private var importerVisible = false

    var body: some View {
        VStack(alignment: .leading, spacing: 0) {
            HStack {
                Text(profile.id.isEmpty ? "New Connection" : "Edit Connection")
                    .font(.title2.bold())
                Spacer()
            }
            .padding()
            Divider()

            Form {
                Picker("Driver", selection: $profile.driver) {
                    ForEach(DriverKind.allCases) { d in
                        Text(d.displayName).tag(d)
                    }
                }
                TextField("Name", text: $profile.name, prompt: Text("My database"))

                if profile.driver == .sqlite {
                    HStack {
                        TextField("Database file", text: $profile.database,
                                   prompt: Text("/path/to/file.db"))
                        Button("Browse…") { importerVisible = true }
                        Button("Create New…") { createNewSQLite() }
                    }
                } else {
                    HStack {
                        TextField("Host", text: $profile.host, prompt: Text("localhost"))
                        TextField("Port", value: $profile.port, format: .number)
                            .frame(width: 80)
                    }
                    TextField("Database", text: $profile.database)
                    TextField("User", text: $profile.user)
                    SecureField("Password", text: $profile.password)
                }
            }
            .formStyle(.grouped)

            if let status = status {
                HStack(spacing: 6) {
                    Image(systemName: status.1 ? "exclamationmark.triangle.fill"
                                                 : "checkmark.circle.fill")
                    Text(status.0).lineLimit(2)
                    Spacer()
                }
                .foregroundStyle(status.1 ? .red : .green)
                .padding(.horizontal)
            }

            Divider()
            HStack {
                Button("Cancel", role: .cancel, action: onCancel)
                    .keyboardShortcut(.cancelAction)
                Spacer()
                Button("Test") { test() }
                    .disabled(!isValid)
                Button("Save & Connect") { onSave(filledName(profile)) }
                    .keyboardShortcut(.defaultAction)
                    .buttonStyle(.borderedProminent)
                    .disabled(!isValid)
            }
            .padding()
        }
        .frame(width: 560, height: 460)
        .fileImporter(isPresented: $importerVisible,
                      allowedContentTypes: [.data, .item, UTType(filenameExtension: "db") ?? .data],
                      allowsMultipleSelection: false) { result in
            if case .success(let urls) = result, let url = urls.first {
                profile.database = url.path(percentEncoded: false)
            }
        }
    }

    private var isValid: Bool {
        switch profile.driver {
        case .sqlite, .duckdb:  return !profile.database.isEmpty
        case .postgres, .mysql: return !profile.host.isEmpty
        }
    }

    private func filledName(_ p: ConnectionProfile) -> ConnectionProfile {
        var p = p
        if p.name.isEmpty {
            switch p.driver {
            case .sqlite, .duckdb:
                p.name = (p.database as NSString).lastPathComponent.isEmpty
                       ? p.driver.displayName
                       : (p.database as NSString).lastPathComponent
            case .postgres, .mysql:
                p.name = "\(p.host)\(p.database.isEmpty ? "" : "/\(p.database)")"
            }
        }
        return p
    }

    private func test() {
        let p = filledName(profile)
        if let err = ConnectionStore.testTransient(p) {
            status = (err, true)
        } else {
            status = ("Connection OK", false)
        }
    }

    private func createNewSQLite() {
        let panel = NSSavePanel()
        panel.title = "Create SQLite Database"
        panel.nameFieldStringValue = profile.name.isEmpty
            ? "database.db" : "\(profile.name).db"
        panel.canCreateDirectories = true
        // Default to the Pancakes-managed databases folder so the file lands
        // somewhere predictable; the user can still pick anywhere else.
        panel.directoryURL = ConnectionStore.databasesDir()
        panel.allowedContentTypes = [
            UTType(filenameExtension: "db") ?? .data,
            UTType(filenameExtension: "sqlite") ?? .data,
            UTType(filenameExtension: "sqlite3") ?? .data,
        ]
        guard panel.runModal() == .OK, let url = panel.url else { return }
        try? FileManager.default.removeItem(at: url)
        if let err = ConnectionStore.createSQLite(at: url.path(percentEncoded: false)) {
            status = (err, true)
            return
        }
        profile.database = url.path(percentEncoded: false)
        if profile.name.isEmpty {
            profile.name = url.deletingPathExtension().lastPathComponent
        }
        status = ("Created \(url.lastPathComponent)", false)
    }
}
