import Foundation
import SwiftUI
import AppKit
import PancakesCore

// All five local-service ObservableObjects share the same shape: poll status,
// expose Start/Stop, surface either a saved-profile (SQL services) or a URI
// (everything else). The C ABI is per-service to keep ownership of the
// underlying singletons in C++, so we adapt it here with closures rather
// than try to reach across the C/Swift boundary with vtables.

@MainActor
class LocalServiceClient: ObservableObject {
    enum Status: Equatable { case stopped, running, missingBinaries }

    let displayName: String
    let installHint: String
    let icon: String     // SF Symbol
    let tint: Color

    @Published var status: Status = .stopped
    @Published var port: Int = 0
    @Published var lastError: String? = nil
    @Published var binariesDir: String = ""

    fileprivate let pollStatus: () -> Int32
    fileprivate let pollPort: () -> Int32
    fileprivate let pollBinaries: () -> String
    fileprivate let pollLogTail: () -> String
    fileprivate let doStart: () -> Bool
    fileprivate let doStop: () -> Bool

    private var pollTask: Task<Void, Never>? = nil

    init(displayName: String, installHint: String,
         icon: String, tint: Color,
         pollStatus: @escaping () -> Int32,
         pollPort: @escaping () -> Int32,
         pollBinaries: @escaping () -> String,
         pollLogTail: @escaping () -> String,
         doStart: @escaping () -> Bool,
         doStop: @escaping () -> Bool) {
        self.displayName = displayName
        self.installHint = installHint
        self.icon = icon
        self.tint = tint
        self.pollStatus = pollStatus
        self.pollPort = pollPort
        self.pollBinaries = pollBinaries
        self.pollLogTail = pollLogTail
        self.doStart = doStart
        self.doStop = doStop
        self.binariesDir = pollBinaries()
        refresh()
        pollTask = Task { [weak self] in
            while !Task.isCancelled {
                try? await Task.sleep(nanoseconds: 1_500_000_000)
                guard let self = self else { return }
                await MainActor.run { self.refresh() }
            }
        }
    }

    deinit { pollTask?.cancel() }

    func refresh() {
        let s = pollStatus()
        let next: Status
        switch s {
        case 1: next = .running
        case 2: next = .missingBinaries
        default: next = .stopped
        }
        if next != status { status = next }
        let p = Int(pollPort())
        if p != port { port = p }
    }

    func start() {
        lastError = nil
        if !doStart() { lastError = String(cString: pc_last_error()) }
        refresh()
    }

    func stop() {
        lastError = nil
        if !doStop() { lastError = String(cString: pc_last_error()) }
        refresh()
    }

    func logTail() -> String { pollLogTail() }
}

// MARK: - SQL services (Postgres + MySQL): "Connect" auto-saves a profile.

@MainActor
final class SqlLocalService: LocalServiceClient {
    private let pollProfile: () -> ConnectionProfile?

    init(displayName: String, installHint: String,
         icon: String, tint: Color,
         pollStatus: @escaping () -> Int32,
         pollPort: @escaping () -> Int32,
         pollBinaries: @escaping () -> String,
         pollLogTail: @escaping () -> String,
         doStart: @escaping () -> Bool,
         doStop: @escaping () -> Bool,
         pollProfile: @escaping () -> ConnectionProfile?) {
        self.pollProfile = pollProfile
        super.init(displayName: displayName,
                   installHint: installHint, icon: icon, tint: tint,
                   pollStatus: pollStatus, pollPort: pollPort,
                   pollBinaries: pollBinaries,
                   pollLogTail: pollLogTail, doStart: doStart, doStop: doStop)
    }

    func ensureProfile() -> ConnectionProfile? { pollProfile() }
}

// MARK: - Non-SQL services (Valkey/Mongo/Cassandra): expose a URI to copy.

@MainActor
final class UriLocalService: LocalServiceClient {
    let cliCommand: String        // first arg is the binary, rest pre-formatted
    private let pollUri: () -> String

    init(displayName: String, installHint: String,
         icon: String, tint: Color,
         cliCommand: String,
         pollStatus: @escaping () -> Int32,
         pollPort: @escaping () -> Int32,
         pollBinaries: @escaping () -> String,
         pollLogTail: @escaping () -> String,
         doStart: @escaping () -> Bool,
         doStop: @escaping () -> Bool,
         pollUri: @escaping () -> String) {
        self.cliCommand = cliCommand
        self.pollUri = pollUri
        super.init(displayName: displayName,
                   installHint: installHint, icon: icon, tint: tint,
                   pollStatus: pollStatus, pollPort: pollPort,
                   pollBinaries: pollBinaries,
                   pollLogTail: pollLogTail, doStart: doStart, doStop: doStop)
    }

    var uri: String { pollUri() }

    func copyURI() {
        let pb = NSPasteboard.general
        pb.clearContents()
        pb.setString(uri, forType: .string)
    }

    func openInTerminal() {
        // Run the CLI command in a fresh Terminal.app window via osascript.
        // Not ideal long-term (no error handling, depends on Terminal being
        // installed) but it's two lines and works for the dev-local use case.
        let script = """
        tell application "Terminal"
            do script "\(cliCommand)"
            activate
        end tell
        """
        let task = Process()
        task.launchPath = "/usr/bin/osascript"
        task.arguments = ["-e", script]
        try? task.run()
    }
}

// MARK: - Convenience C-string helper.

private func cstr(_ ptr: UnsafeMutablePointer<CChar>?) -> String {
    guard let p = ptr else { return "" }
    defer { pc_free_string(p) }
    return String(cString: p)
}

private func decodeProfile(_ ptr: UnsafeMutablePointer<CChar>?) -> ConnectionProfile? {
    guard let p = ptr else { return nil }
    defer { pc_free_string(p) }
    let json = String(cString: p)
    return try? JSONDecoder().decode(ConnectionProfile.self,
                                     from: Data(json.utf8))
}

// MARK: - Factory functions wired to the per-service C entry points.

@MainActor
func makePostgresService() -> SqlLocalService {
    SqlLocalService(
        displayName: "Postgres",
        installHint: "Install Postgres.app or `brew install postgresql@17`.",
        icon: "leaf.circle.fill",
        tint: .blue,
        pollStatus:   { Int32(pc_local_pg_status()) },
        pollPort:     { Int32(pc_local_pg_port()) },
        pollBinaries: { cstr(pc_local_pg_binaries_dir()) },
        pollLogTail:  { cstr(pc_local_pg_log_tail()) },
        doStart:      { pc_local_pg_start() },
        doStop:       { pc_local_pg_stop() },
        pollProfile:  { decodeProfile(pc_local_pg_ensure_profile()) }
    )
}

@MainActor
func makeMysqlService() -> SqlLocalService {
    SqlLocalService(
        displayName: "MySQL",
        installHint: "Install via `brew install mariadb` or `brew install mysql`.",
        icon: "dolphin.fill",
        tint: .orange,
        pollStatus:   { Int32(pc_local_mysql_status()) },
        pollPort:     { Int32(pc_local_mysql_port()) },
        pollBinaries: { cstr(pc_local_mysql_binaries_dir()) },
        pollLogTail:  { cstr(pc_local_mysql_log_tail()) },
        doStart:      { pc_local_mysql_start() },
        doStop:       { pc_local_mysql_stop() },
        pollProfile:  { decodeProfile(pc_local_mysql_ensure_profile()) }
    )
}

@MainActor
func makeValkeyService() -> UriLocalService {
    UriLocalService(
        displayName: "Valkey",
        installHint: "Install via `brew install valkey` (or `brew install redis`).",
        icon: "memorychip",
        tint: .red,
        cliCommand: "redis-cli -p \(Int(pc_local_valkey_port()))",
        pollStatus:   { Int32(pc_local_valkey_status()) },
        pollPort:     { Int32(pc_local_valkey_port()) },
        pollBinaries: { cstr(pc_local_valkey_binaries_dir()) },
        pollLogTail:  { cstr(pc_local_valkey_log_tail()) },
        doStart:      { pc_local_valkey_start() },
        doStop:       { pc_local_valkey_stop() },
        pollUri:      { cstr(pc_local_valkey_uri()) }
    )
}

@MainActor
func makeMongoService() -> UriLocalService {
    UriLocalService(
        displayName: "MongoDB",
        installHint: "Install via `brew tap mongodb/brew && brew install mongodb-community`.",
        icon: "tray.full.fill",
        tint: .green,
        cliCommand: "mongosh --port \(Int(pc_local_mongo_port()))",
        pollStatus:   { Int32(pc_local_mongo_status()) },
        pollPort:     { Int32(pc_local_mongo_port()) },
        pollBinaries: { cstr(pc_local_mongo_binaries_dir()) },
        pollLogTail:  { cstr(pc_local_mongo_log_tail()) },
        doStart:      { pc_local_mongo_start() },
        doStop:       { pc_local_mongo_stop() },
        pollUri:      { cstr(pc_local_mongo_uri()) }
    )
}

@MainActor
func makeCassandraService() -> UriLocalService {
    UriLocalService(
        displayName: "Cassandra",
        installHint: "Install via `brew install cassandra` (requires Java).",
        icon: "square.stack.3d.up.fill",
        tint: .purple,
        cliCommand: "cqlsh 127.0.0.1 \(Int(pc_local_cassandra_port()))",
        pollStatus:   { Int32(pc_local_cassandra_status()) },
        pollPort:     { Int32(pc_local_cassandra_port()) },
        pollBinaries: { cstr(pc_local_cassandra_binaries_dir()) },
        pollLogTail:  { cstr(pc_local_cassandra_log_tail()) },
        doStart:      { pc_local_cassandra_start() },
        doStop:       { pc_local_cassandra_stop() },
        pollUri:      { cstr(pc_local_cassandra_uri()) }
    )
}

// MARK: - Panel view

@MainActor
final class LocalServicesController: ObservableObject {
    let postgres:  SqlLocalService = makePostgresService()
    let mysql:     SqlLocalService = makeMysqlService()
    let valkey:    UriLocalService = makeValkeyService()
    let mongo:     UriLocalService = makeMongoService()
    let cassandra: UriLocalService = makeCassandraService()
}

struct LocalServicesPanel: View {
    @ObservedObject var controller: LocalServicesController
    var onConnectSQL: (ConnectionProfile) -> Void

    var body: some View {
        VStack(spacing: 6) {
            SqlServiceCard(service: controller.postgres,  onConnect: onConnectSQL)
            SqlServiceCard(service: controller.mysql,     onConnect: onConnectSQL)
            UriServiceCard(service: controller.valkey)
            UriServiceCard(service: controller.mongo)
            UriServiceCard(service: controller.cassandra)
        }
        .padding(.horizontal, 6)
        .padding(.top, 6)
    }
}

private struct ServiceHeader: View {
    let service: LocalServiceClient
    var body: some View {
        HStack(spacing: 6) {
            Image(systemName: "circle.fill")
                .font(.system(size: 7))
                .foregroundStyle(dotColor)
            Image(systemName: service.icon)
                .foregroundStyle(service.tint)
                .frame(width: 16)
            Text(service.displayName).font(.callout.bold())
            Spacer()
            Text("port \(service.port)")
                .font(.caption2)
                .foregroundStyle(.secondary)
                .monospacedDigit()
        }
    }
    private var dotColor: Color {
        switch service.status {
        case .running:         return .green
        case .stopped:         return .secondary
        case .missingBinaries: return .red
        }
    }
}

private struct SqlServiceCard: View {
    @ObservedObject var service: SqlLocalService
    var onConnect: (ConnectionProfile) -> Void

    @State private var working = false
    @State private var showLog = false

    var body: some View {
        VStack(alignment: .leading, spacing: 4) {
            ServiceHeader(service: service)
            actionRow
            if let err = service.lastError {
                ErrorLine(text: err) { showLog = true }
            }
        }
        .padding(8)
        .background(.regularMaterial, in: RoundedRectangle(cornerRadius: 6))
        .sheet(isPresented: $showLog) {
            LogSheet(name: service.displayName, log: service.logTail()) {
                showLog = false
            }
        }
    }

    @ViewBuilder
    private var actionRow: some View {
        switch service.status {
        case .running:
            HStack(spacing: 6) {
                Button {
                    if let p = service.ensureProfile() { onConnect(p) }
                } label: { Label("Connect", systemImage: "bolt.fill") }
                .buttonStyle(.borderedProminent)
                .controlSize(.small)
                Button {
                    working = true
                    Task { @MainActor in service.stop(); working = false }
                } label: { Label("Stop", systemImage: "stop.fill") }
                .controlSize(.small)
                .disabled(working)
                Spacer()
            }
        case .stopped:
            HStack(spacing: 6) {
                Button {
                    working = true
                    Task { @MainActor in
                        service.start()
                        _ = service.ensureProfile()
                        working = false
                    }
                } label: {
                    if working { ProgressView().controlSize(.small) }
                    else      { Label("Start", systemImage: "play.fill") }
                }
                .buttonStyle(.borderedProminent)
                .controlSize(.small)
                .disabled(working)
                Spacer()
            }
        case .missingBinaries:
            Text(service.installHint)
                .font(.caption2)
                .foregroundStyle(.tertiary)
                .lineLimit(2)
        }
    }
}

private struct UriServiceCard: View {
    @ObservedObject var service: UriLocalService

    @State private var working = false
    @State private var showLog = false
    @State private var copied = false

    var body: some View {
        VStack(alignment: .leading, spacing: 4) {
            ServiceHeader(service: service)
            actionRow
            if let err = service.lastError {
                ErrorLine(text: err) { showLog = true }
            }
        }
        .padding(8)
        .background(.regularMaterial, in: RoundedRectangle(cornerRadius: 6))
        .sheet(isPresented: $showLog) {
            LogSheet(name: service.displayName, log: service.logTail()) {
                showLog = false
            }
        }
    }

    @ViewBuilder
    private var actionRow: some View {
        switch service.status {
        case .running:
            HStack(spacing: 6) {
                Button {
                    service.copyURI()
                    copied = true
                    Task { @MainActor in
                        try? await Task.sleep(nanoseconds: 1_500_000_000)
                        copied = false
                    }
                } label: {
                    Label(copied ? "Copied!" : "Copy URI",
                          systemImage: copied ? "checkmark" : "doc.on.doc")
                }
                .buttonStyle(.bordered)
                .controlSize(.small)
                Button {
                    service.openInTerminal()
                } label: { Label("Shell", systemImage: "terminal") }
                .controlSize(.small)
                Button {
                    working = true
                    Task { @MainActor in service.stop(); working = false }
                } label: { Label("Stop", systemImage: "stop.fill") }
                .controlSize(.small)
                .disabled(working)
                Spacer()
            }
            Text(service.uri)
                .font(.system(size: 10, design: .monospaced))
                .foregroundStyle(.secondary)
                .lineLimit(1)
                .truncationMode(.middle)
        case .stopped:
            HStack(spacing: 6) {
                Button {
                    working = true
                    Task { @MainActor in service.start(); working = false }
                } label: {
                    if working { ProgressView().controlSize(.small) }
                    else      { Label("Start", systemImage: "play.fill") }
                }
                .buttonStyle(.borderedProminent)
                .controlSize(.small)
                .disabled(working)
                Spacer()
            }
        case .missingBinaries:
            Text(service.installHint)
                .font(.caption2)
                .foregroundStyle(.tertiary)
                .lineLimit(2)
        }
    }
}

private struct ErrorLine: View {
    let text: String
    var onShowLog: () -> Void
    var body: some View {
        VStack(alignment: .leading, spacing: 2) {
            HStack(alignment: .top, spacing: 4) {
                Image(systemName: "exclamationmark.triangle.fill")
                    .foregroundStyle(.orange)
                    .font(.caption2)
                Text(text)
                    .font(.caption2)
                    .foregroundStyle(.orange)
                    .lineLimit(3)
            }
            Button("Show log", action: onShowLog)
                .buttonStyle(.link)
                .font(.caption2)
        }
    }
}

private struct LogSheet: View {
    let name: String
    let log: String
    var onClose: () -> Void

    var body: some View {
        VStack(alignment: .leading, spacing: 0) {
            HStack {
                Text("\(name) Log").font(.headline)
                Spacer()
                Button("Close", action: onClose).keyboardShortcut(.cancelAction)
            }
            .padding(10)
            Divider()
            ScrollView {
                Text(log.isEmpty ? "(log is empty)" : log)
                    .font(.system(size: 11, design: .monospaced))
                    .frame(maxWidth: .infinity, alignment: .leading)
                    .padding(10)
                    .textSelection(.enabled)
            }
        }
        .frame(width: 640, height: 420)
    }
}
