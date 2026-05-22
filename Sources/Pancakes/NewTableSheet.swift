import SwiftUI
import PancakesCore

// Sheet for creating a new table. The user describes columns in a small form;
// we generate a CREATE TABLE statement appropriate for the active driver and
// run it against the live connection. On success the parent refreshes the
// schema tree.
struct NewTableSheet: View {
    let connection: LiveConnection
    let driver: DriverKind
    var onSaved: (String) -> Void   // table name
    var onCancel: () -> Void

    @State private var tableName: String = ""
    @State private var columns: [ColumnDef] = NewTableSheet.defaultColumns(for: .sqlite)
    @State private var status: (String, Bool)? = nil   // (msg, isError)
    @State private var working = false

    struct ColumnDef: Identifiable {
        let id = UUID()
        var name: String = ""
        var type: String = "TEXT"
        var primaryKey: Bool = false
        var notNull: Bool = false
        var defaultValue: String = ""
    }

    var body: some View {
        VStack(alignment: .leading, spacing: 0) {
            HStack {
                Image(systemName: "tablecells.fill")
                    .foregroundStyle(.green)
                Text("New Table").font(.title2.bold())
                Text("(\(driver.displayName))")
                    .foregroundStyle(.secondary)
                    .font(.callout)
                Spacer()
            }
            .padding(.horizontal, 16)
            .padding(.top, 14)
            .padding(.bottom, 8)
            Divider()

            Form {
                Section {
                    TextField("Table name", text: $tableName,
                               prompt: Text("my_table"))
                        .textFieldStyle(.roundedBorder)
                }

                Section("Columns") {
                    columnsHeader
                    ForEach($columns) { $col in
                        columnRow($col)
                    }
                    Button {
                        columns.append(ColumnDef(name: "", type: defaultType()))
                    } label: {
                        Label("Add column", systemImage: "plus.circle")
                    }
                    .buttonStyle(.borderless)
                }

                Section("Generated SQL") {
                    ScrollView {
                        Text(generatedSQL())
                            .font(.system(size: 11, design: .monospaced))
                            .frame(maxWidth: .infinity, alignment: .leading)
                            .padding(8)
                            .textSelection(.enabled)
                    }
                    .frame(height: 90)
                    .background(Color(NSColor.textBackgroundColor),
                                in: RoundedRectangle(cornerRadius: 4))
                    .overlay(
                        RoundedRectangle(cornerRadius: 4)
                            .stroke(Color(NSColor.separatorColor))
                    )
                }
            }
            .formStyle(.grouped)

            if let status = status {
                HStack(spacing: 6) {
                    Image(systemName: status.1 ? "exclamationmark.triangle.fill"
                                                 : "checkmark.circle.fill")
                    Text(status.0).lineLimit(3)
                    Spacer()
                }
                .foregroundStyle(status.1 ? .red : .green)
                .padding(.horizontal, 16)
                .padding(.bottom, 6)
            }

            Divider()
            HStack {
                Button("Cancel", role: .cancel, action: onCancel)
                    .keyboardShortcut(.cancelAction)
                Spacer()
                Button {
                    create()
                } label: {
                    if working {
                        ProgressView().controlSize(.small)
                    } else {
                        Text("Create Table")
                    }
                }
                .keyboardShortcut(.defaultAction)
                .buttonStyle(.borderedProminent)
                .disabled(!isValid || working)
            }
            .padding(12)
        }
        .frame(width: 640, height: 560)
        .onAppear {
            columns = NewTableSheet.defaultColumns(for: driver)
        }
    }

    // MARK: - Column row

    private var columnsHeader: some View {
        HStack(spacing: 6) {
            Text("Name").frame(maxWidth: .infinity, alignment: .leading)
            Text("Type").frame(width: 130, alignment: .leading)
            Text("PK").frame(width: 30)
            Text("NN").frame(width: 30)
            Text("Default").frame(width: 110, alignment: .leading)
            Spacer().frame(width: 22)
        }
        .font(.caption.bold())
        .foregroundStyle(.secondary)
    }

    private func columnRow(_ col: Binding<ColumnDef>) -> some View {
        HStack(spacing: 6) {
            TextField("col_name", text: col.name)
                .textFieldStyle(.roundedBorder)
                .frame(maxWidth: .infinity)
            Menu {
                ForEach(typeChoices(), id: \.self) { t in
                    Button(t) { col.wrappedValue.type = t }
                }
            } label: {
                HStack(spacing: 4) {
                    TextField("type", text: col.type)
                        .textFieldStyle(.roundedBorder)
                    Image(systemName: "chevron.down")
                        .font(.caption2)
                        .foregroundStyle(.secondary)
                }
            }
            .menuStyle(.borderlessButton)
            .frame(width: 130)
            Toggle("", isOn: col.primaryKey)
                .labelsHidden()
                .toggleStyle(.checkbox)
                .frame(width: 30)
            Toggle("", isOn: col.notNull)
                .labelsHidden()
                .toggleStyle(.checkbox)
                .frame(width: 30)
            TextField("", text: col.defaultValue,
                       prompt: Text("optional"))
                .textFieldStyle(.roundedBorder)
                .frame(width: 110)
            Button(role: .destructive) {
                if let idx = columns.firstIndex(where: { $0.id == col.wrappedValue.id }) {
                    columns.remove(at: idx)
                }
            } label: {
                Image(systemName: "minus.circle")
            }
            .buttonStyle(.borderless)
            .disabled(columns.count <= 1)
        }
    }

    // MARK: - Validation & SQL generation

    private var isValid: Bool {
        let trimmed = tableName.trimmingCharacters(in: .whitespacesAndNewlines)
        if trimmed.isEmpty { return false }
        // Need at least one named column.
        return columns.contains(where: {
            !$0.name.trimmingCharacters(in: .whitespaces).isEmpty &&
            !$0.type.trimmingCharacters(in: .whitespaces).isEmpty
        })
    }

    private func quotedIdent(_ s: String) -> String {
        let escaped = s.replacingOccurrences(of: "\"", with: "\"\"")
        return "\"\(escaped)\""
    }

    private func quotedLiteral(_ s: String) -> String {
        let escaped = s.replacingOccurrences(of: "'", with: "''")
        return "'\(escaped)'"
    }

    private func generatedSQL() -> String {
        let trimmedName = tableName.trimmingCharacters(in: .whitespacesAndNewlines)
        guard !trimmedName.isEmpty else { return "-- enter a table name" }

        var lines: [String] = []
        let validCols = columns.filter {
            !$0.name.trimmingCharacters(in: .whitespaces).isEmpty &&
            !$0.type.trimmingCharacters(in: .whitespaces).isEmpty
        }
        guard !validCols.isEmpty else { return "-- add at least one column" }

        for col in validCols {
            let name = col.name.trimmingCharacters(in: .whitespaces)
            let type = col.type.trimmingCharacters(in: .whitespaces)
            var parts = [quotedIdent(name), type]
            if col.primaryKey { parts.append("PRIMARY KEY") }
            if col.notNull && !col.primaryKey { parts.append("NOT NULL") }
            if !col.defaultValue.isEmpty {
                let dv = col.defaultValue.trimmingCharacters(in: .whitespaces)
                // Heuristic: numeric / boolean / SQL keyword literals are
                // passed through unquoted; everything else gets single-quoted.
                let asLower = dv.lowercased()
                let unquoted: Bool =
                    Double(dv) != nil ||
                    ["true", "false", "null",
                     "current_timestamp", "current_date", "current_time",
                     "now()"].contains(asLower)
                parts.append("DEFAULT " + (unquoted ? dv : quotedLiteral(dv)))
            }
            lines.append("  " + parts.joined(separator: " "))
        }
        return "CREATE TABLE \(quotedIdent(trimmedName)) (\n"
            + lines.joined(separator: ",\n")
            + "\n);"
    }

    // MARK: - Execute

    private func create() {
        let sql = generatedSQL()
        working = true
        status = nil

        // Run on a background queue so the UI doesn't block on slow servers.
        Task { @MainActor in
            let result = connection.execute(sql)
            working = false
            if !result.error.isEmpty {
                status = (result.error, true)
                return
            }
            onSaved(tableName.trimmingCharacters(in: .whitespacesAndNewlines))
        }
    }

    // MARK: - Driver-specific defaults

    private func defaultType() -> String {
        switch driver {
        case .sqlite, .duckdb:  return "TEXT"
        case .postgres:         return "TEXT"
        case .mysql:            return "VARCHAR(255)"
        }
    }

    private func typeChoices() -> [String] {
        switch driver {
        case .sqlite:
            return ["INTEGER", "TEXT", "REAL", "BLOB", "NUMERIC",
                    "BOOLEAN", "DATETIME"]
        case .postgres:
            return ["TEXT", "VARCHAR(255)",
                    "INTEGER", "BIGINT", "SMALLINT",
                    "SERIAL", "BIGSERIAL",
                    "BOOLEAN",
                    "REAL", "DOUBLE PRECISION", "NUMERIC",
                    "DATE", "TIME", "TIMESTAMP", "TIMESTAMPTZ",
                    "UUID", "JSON", "JSONB", "BYTEA"]
        case .mysql:
            return ["VARCHAR(255)", "TEXT", "INT", "BIGINT",
                    "FLOAT", "DOUBLE", "DECIMAL(10,2)",
                    "DATETIME", "DATE", "TIME", "TIMESTAMP",
                    "TINYINT", "BOOLEAN", "BLOB", "JSON"]
        case .duckdb:
            return ["INTEGER", "BIGINT", "DOUBLE", "REAL",
                    "VARCHAR", "TEXT", "BOOLEAN",
                    "DATE", "TIME", "TIMESTAMP", "TIMESTAMPTZ",
                    "BLOB", "UUID", "JSON",
                    "DECIMAL(18,2)", "STRUCT", "LIST"]
        }
    }

    static func defaultColumns(for driver: DriverKind) -> [ColumnDef] {
        switch driver {
        case .sqlite:
            return [
                ColumnDef(name: "id", type: "INTEGER", primaryKey: true, notNull: true),
                ColumnDef(name: "name", type: "TEXT"),
            ]
        case .postgres:
            return [
                ColumnDef(name: "id", type: "SERIAL", primaryKey: true, notNull: true),
                ColumnDef(name: "name", type: "TEXT"),
            ]
        case .mysql:
            return [
                ColumnDef(name: "id", type: "INT", primaryKey: true, notNull: true),
                ColumnDef(name: "name", type: "VARCHAR(255)"),
            ]
        case .duckdb:
            return [
                ColumnDef(name: "id", type: "INTEGER", primaryKey: true, notNull: true),
                ColumnDef(name: "name", type: "VARCHAR"),
            ]
        }
    }
}
