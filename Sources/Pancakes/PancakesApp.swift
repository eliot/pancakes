import SwiftUI
import AppKit
import PancakesCore

@main
struct PancakesApp: App {
    init() {
        // Use the platform default config path.
        pc_init(nil)
        // Running as a bare SwiftPM executable (not inside an .app bundle)
        // means macOS treats us as a background process by default — the
        // window comes up but the app stays unactivated, so the user never
        // sees it. Force a regular activation policy and bring us forward.
        NSApplication.shared.setActivationPolicy(.regular)
        DispatchQueue.main.async {
            NSApplication.shared.activate(ignoringOtherApps: true)
            NSApplication.shared.windows.first?.makeKeyAndOrderFront(nil)
        }
    }

    var body: some Scene {
        WindowGroup("Pancakes") {
            ContentView()
                .frame(minWidth: 960, minHeight: 600)
        }
        .windowStyle(.hiddenTitleBar)
        .commands {
            CommandGroup(replacing: .newItem) {
                Button("New Connection…") {
                    NotificationCenter.default.post(name: .newConnection, object: nil)
                }
                .keyboardShortcut("n", modifiers: [.command])
                Button("Create SQLite Database…") {
                    NotificationCenter.default.post(name: .createSQLite, object: nil)
                }
                .keyboardShortcut("n", modifiers: [.command, .shift])
                Button("Open Parquet / Delta / Iceberg…") {
                    NotificationCenter.default.post(name: .openLakehouse, object: nil)
                }
                .keyboardShortcut("o", modifiers: [.command, .shift])
                Divider()
                Button("New Query Tab") {
                    NotificationCenter.default.post(name: .newQueryTab, object: nil)
                }
                .keyboardShortcut("t", modifiers: [.command])
            }
            CommandMenu("Query") {
                Button("Run Statement") {
                    NotificationCenter.default.post(name: .runStatement, object: nil)
                }
                .keyboardShortcut(.return, modifiers: [.command])
                // Alternate: F5, the familiar shortcut from SSMS / DBeaver.
                // Plain SwiftUI `keyboardShortcut` doesn't have a built-in
                // f-key constant, so we construct one from the macOS NSF5
                // unicode value (0xF705).
                Button("Run Statement (F5)") {
                    NotificationCenter.default.post(name: .runStatement, object: nil)
                }
                .keyboardShortcut(KeyEquivalent.f5, modifiers: [])
                Button("Save Query…") {
                    NotificationCenter.default.post(name: .saveQuery, object: nil)
                }
                .keyboardShortcut("s", modifiers: [.command])
            }
            CommandGroup(after: .toolbar) {
                Divider()
                Button("Zoom In") {
                    FontSize.bump(+1)
                }
                .keyboardShortcut("=", modifiers: [.command])
                Button("Zoom Out") {
                    FontSize.bump(-1)
                }
                .keyboardShortcut("-", modifiers: [.command])
                Button("Actual Size") {
                    FontSize.reset()
                }
                .keyboardShortcut("0", modifiers: [.command])
            }
        }
    }
}

// Globally-accessible font-size knob. We keep the single source of truth in
// UserDefaults via @AppStorage, so any view that observes "editorFontSize"
// automatically refreshes when it changes.
enum FontSize {
    static let key = "editorFontSize"
    static let defaultSize: Double = 13
    static let minSize: Double = 9
    static let maxSize: Double = 28

    static func current() -> Double {
        let v = UserDefaults.standard.double(forKey: key)
        return v == 0 ? defaultSize : v
    }

    static func set(_ size: Double) {
        let clamped = min(max(size, minSize), maxSize)
        UserDefaults.standard.set(clamped, forKey: key)
        NotificationCenter.default.post(name: .fontSizeChanged, object: nil)
    }

    static func bump(_ delta: Double) { set(current() + delta) }
    static func reset() { set(defaultSize) }
}

// SwiftUI's KeyEquivalent has no f-key constants, so we synthesize them
// from Apple's NSF*FunctionKey unicode points (NSF5 = 0xF705).
extension KeyEquivalent {
    static let f5 = KeyEquivalent(Character(Unicode.Scalar(0xF705)!))
}

extension Notification.Name {
    static let newConnection  = Notification.Name("pancakes.newConnection")
    static let createSQLite   = Notification.Name("pancakes.createSQLite")
    static let openLakehouse  = Notification.Name("pancakes.openLakehouse")
    static let newQueryTab    = Notification.Name("pancakes.newQueryTab")
    static let runStatement   = Notification.Name("pancakes.runStatement")
    static let saveQuery      = Notification.Name("pancakes.saveQuery")
    static let fontSizeChanged = Notification.Name("pancakes.fontSizeChanged")
}
