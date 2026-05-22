import SwiftUI

// Tiny modal for naming a query before saving it. Pre-fills with a
// suggestion (the existing name when re-saving, or the first SQL line).
struct SaveQuerySheet: View {
    let initialName: String
    let scopeLabel: String?      // e.g. "Saved to: My DB" or nil for global
    var onSave: (String) -> Void
    var onCancel: () -> Void

    @State private var name: String

    init(initialName: String,
         scopeLabel: String?,
         onSave: @escaping (String) -> Void,
         onCancel: @escaping () -> Void) {
        self.initialName = initialName
        self.scopeLabel = scopeLabel
        self.onSave = onSave
        self.onCancel = onCancel
        self._name = State(initialValue: initialName)
    }

    var body: some View {
        VStack(alignment: .leading, spacing: 0) {
            HStack {
                Image(systemName: "bookmark.fill")
                    .foregroundStyle(.tint)
                Text("Save Query").font(.title3.bold())
                Spacer()
            }
            .padding(.horizontal, 16)
            .padding(.top, 14)
            .padding(.bottom, 8)
            Divider()
            Form {
                TextField("Name", text: $name, prompt: Text("My useful query"))
                    .textFieldStyle(.roundedBorder)
                if let scope = scopeLabel {
                    HStack(spacing: 4) {
                        Image(systemName: "circle.fill")
                            .font(.system(size: 6))
                            .foregroundStyle(.secondary)
                        Text(scope)
                    }
                    .font(.caption)
                    .foregroundStyle(.secondary)
                }
            }
            .formStyle(.grouped)
            Divider()
            HStack {
                Spacer()
                Button("Cancel", role: .cancel, action: onCancel)
                    .keyboardShortcut(.cancelAction)
                Button("Save") {
                    let trimmed = name.trimmingCharacters(in: .whitespacesAndNewlines)
                    onSave(trimmed.isEmpty ? "Untitled" : trimmed)
                }
                .keyboardShortcut(.defaultAction)
                .buttonStyle(.borderedProminent)
                .disabled(name.trimmingCharacters(in: .whitespacesAndNewlines).isEmpty)
            }
            .padding(12)
        }
        .frame(width: 420)
    }
}
