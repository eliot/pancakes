import SwiftUI
import AppKit

// SwiftUI's Table is too rigid for arbitrary column counts known only at
// runtime, so we drive an NSTableView from SwiftUI via NSViewRepresentable.
struct ResultsTable: NSViewRepresentable {
    var result: QueryResult?
    @AppStorage(FontSize.key) private var storedFontSize: Double = FontSize.defaultSize

    private var fontSize: Double {
        // The grid font runs ~1pt smaller than the editor since cells need
        // to fit more text horizontally.
        let editor = storedFontSize == 0 ? FontSize.defaultSize : storedFontSize
        return max(FontSize.minSize, editor - 1)
    }

    func makeNSView(context: Context) -> NSScrollView {
        let scroll = NSScrollView()
        scroll.hasVerticalScroller = true
        scroll.hasHorizontalScroller = true
        scroll.autohidesScrollers = false
        scroll.borderType = .noBorder

        let table = NSTableView()
        table.usesAlternatingRowBackgroundColors = true
        table.gridStyleMask = [.solidVerticalGridLineMask, .solidHorizontalGridLineMask]
        table.gridColor = NSColor.separatorColor
        table.allowsColumnResizing = true
        table.allowsColumnReordering = false
        table.allowsMultipleSelection = false
        table.rowSizeStyle = .small
        table.style = .fullWidth
        table.intercellSpacing = NSSize(width: 0, height: 0)
        table.delegate = context.coordinator
        table.dataSource = context.coordinator
        context.coordinator.table = table

        scroll.documentView = table
        return scroll
    }

    func updateNSView(_ scroll: NSScrollView, context: Context) {
        context.coordinator.fontSize = CGFloat(fontSize)
        context.coordinator.update(result: result)
    }

    func makeCoordinator() -> Coordinator { Coordinator() }

    final class Coordinator: NSObject, NSTableViewDataSource, NSTableViewDelegate {
        weak var table: NSTableView?
        var result: QueryResult?
        var fontSize: CGFloat = 12

        func update(result: QueryResult?) {
            self.result = result
            guard let table = table else { return }
            // Resize the row height to leave a couple of pixels of breathing
            // room around the new font.
            table.rowHeight = fontSize + 8

            // Rebuild columns to match the new result.
            for col in table.tableColumns { table.removeTableColumn(col) }
            if let r = result {
                // Row number column.
                let rowNum = NSTableColumn(identifier: NSUserInterfaceItemIdentifier("__row__"))
                rowNum.title = "#"
                rowNum.width = 50
                rowNum.minWidth = 30
                rowNum.maxWidth = 80
                rowNum.resizingMask = .userResizingMask
                table.addTableColumn(rowNum)

                for (i, c) in r.columns.enumerated() {
                    let col = NSTableColumn(identifier: NSUserInterfaceItemIdentifier("col\(i)"))
                    let header = c.type.isEmpty ? c.name : "\(c.name)  \u{200A}\(c.type)"
                    col.title = header
                    col.width = 140
                    col.minWidth = 50
                    col.resizingMask = .userResizingMask
                    table.addTableColumn(col)
                }
            }
            table.reloadData()
        }

        func numberOfRows(in tableView: NSTableView) -> Int {
            result?.rowCount ?? 0
        }

        func tableView(_ tableView: NSTableView,
                       viewFor tableColumn: NSTableColumn?,
                       row: Int) -> NSView? {
            guard let col = tableColumn, let r = result else { return nil }
            let id = NSUserInterfaceItemIdentifier("PancakesCell")
            let view = (tableView.makeView(withIdentifier: id, owner: self) as? NSTableCellView)
                ?? makeCell(id: id)
            // Reused cells keep their old font; refresh to the current size
            // every reuse so ⌘+/⌘- changes are picked up on scroll.
            view.textField?.font = NSFont.monospacedSystemFont(ofSize: fontSize, weight: .regular)

            if col.identifier.rawValue == "__row__" {
                view.textField?.stringValue = "\(row + 1)"
                view.textField?.textColor = NSColor.secondaryLabelColor
                view.textField?.alignment = .right
            } else if col.identifier.rawValue.hasPrefix("col"),
                      let idx = Int(col.identifier.rawValue.dropFirst(3)) {
                let (text, isNull) = r.cell(row: row, col: idx)
                if isNull {
                    view.textField?.stringValue = "NULL"
                    view.textField?.textColor = NSColor.tertiaryLabelColor
                } else {
                    view.textField?.stringValue = text
                    view.textField?.textColor = NSColor.labelColor
                }
                view.textField?.alignment = .left
            }
            return view
        }

        private func makeCell(id: NSUserInterfaceItemIdentifier) -> NSTableCellView {
            let cell = NSTableCellView()
            cell.identifier = id
            let tf = NSTextField(labelWithString: "")
            tf.font = NSFont.monospacedSystemFont(ofSize: fontSize, weight: .regular)
            tf.lineBreakMode = .byTruncatingTail
            tf.translatesAutoresizingMaskIntoConstraints = false
            cell.addSubview(tf)
            cell.textField = tf
            NSLayoutConstraint.activate([
                tf.leadingAnchor.constraint(equalTo: cell.leadingAnchor, constant: 6),
                tf.trailingAnchor.constraint(equalTo: cell.trailingAnchor, constant: -6),
                tf.centerYAnchor.constraint(equalTo: cell.centerYAnchor),
            ])
            return cell
        }
    }
}

// Status footer shown beneath the results table.
struct ResultsStatusBar: View {
    let result: QueryResult?
    var isRunning: Bool = false

    var body: some View {
        HStack(spacing: 6) {
            if isRunning {
                ProgressView().controlSize(.small)
                Text("Running…").foregroundStyle(.secondary)
            } else if let r = result {
                if !r.error.isEmpty {
                    Image(systemName: "exclamationmark.triangle.fill")
                        .foregroundStyle(.red)
                    Text(r.error).foregroundStyle(.red).lineLimit(1)
                } else if r.columns.isEmpty {
                    Image(systemName: "checkmark.circle.fill")
                        .foregroundStyle(.green)
                    Text("OK • \(r.rowsAffected) rows affected • \(String(format: "%.1f", r.elapsedMs)) ms")
                } else {
                    Text("\(r.rowCount) rows • \(String(format: "%.1f", r.elapsedMs)) ms")
                }
            } else {
                Text("Ready").foregroundStyle(.secondary)
            }
            Spacer()
        }
        .font(.caption)
        .padding(.horizontal, 10)
        .padding(.vertical, 4)
        .background(.regularMaterial)
    }
}
