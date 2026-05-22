import SwiftUI

// ER-style schema diagram. Tables are rendered as cards arranged in a grid;
// each card is draggable. Foreign keys connect from one card's column row to
// the target column's row using a Canvas-drawn cubic curve.
struct DiagramView: View {
    let connection: LiveConnection?
    var onDismiss: () -> Void = {}

    @State private var data: DiagramData? = nil
    @State private var loading = true
    @State private var error: String? = nil
    @State private var positions: [String: CGPoint] = [:]
    @State private var dragStartPositions: [String: CGPoint] = [:]
    @State private var canvasSize: CGSize = .zero
    @State private var pan: CGSize = .zero
    @State private var panStart: CGSize = .zero
    @State private var zoom: CGFloat = 1.0

    private let cardWidth: CGFloat   = 220
    private let rowHeight: CGFloat   = 22
    private let cardPadding: CGFloat = 8
    private let columnsPerRow: Int   = 3
    private let cardGapX: CGFloat    = 60
    private let cardGapY: CGFloat    = 60

    var body: some View {
        VStack(spacing: 0) {
            header
            Divider()
            content
        }
        .frame(minWidth: 800, minHeight: 600)
        .task(id: connection?.id) { load() }
    }

    private var header: some View {
        HStack {
            Image(systemName: "square.grid.3x3.topleft.filled")
            Text("Database Diagram").font(.headline)
            if let n = data?.tables.count {
                Text("• \(n) tables, \(data?.foreign_keys.count ?? 0) FKs")
                    .foregroundStyle(.secondary)
            }
            Spacer()
            Button {
                resetLayout()
            } label: { Label("Re-layout", systemImage: "arrow.counterclockwise") }
            Button("Done", action: onDismiss)
                .keyboardShortcut(.cancelAction)
        }
        .padding(10)
    }

    @ViewBuilder
    private var content: some View {
        if loading {
            ProgressView("Loading schema…")
                .frame(maxWidth: .infinity, maxHeight: .infinity)
        } else if let error = error {
            VStack(spacing: 8) {
                Image(systemName: "exclamationmark.triangle.fill")
                    .foregroundStyle(.red)
                Text(error)
            }
            .frame(maxWidth: .infinity, maxHeight: .infinity)
        } else if let data = data, !data.tables.isEmpty {
            diagramCanvas(data: data)
        } else {
            ContentUnavailableView("Empty database",
                                    systemImage: "tray",
                                    description: Text("Create a table to see it here."))
        }
    }

    @ViewBuilder
    private func diagramCanvas(data: DiagramData) -> some View {
        GeometryReader { geo in
            ZStack(alignment: .topLeading) {
                // Background grid for reference.
                Canvas { ctx, size in
                    let step: CGFloat = 24 * zoom
                    let dot = Color.secondary.opacity(0.18)
                    var x = pan.width.truncatingRemainder(dividingBy: step)
                    while x < size.width {
                        var y = pan.height.truncatingRemainder(dividingBy: step)
                        while y < size.height {
                            ctx.fill(Path(ellipseIn: CGRect(x: x, y: y, width: 1.5, height: 1.5)),
                                     with: .color(dot))
                            y += step
                        }
                        x += step
                    }
                }

                // FK lines (drawn first so they sit behind the cards).
                Canvas { ctx, _ in
                    for fk in data.foreign_keys {
                        guard let fromRect = rect(forColumnIn: fk.from_table,
                                                  column: fk.from_column,
                                                  in: data),
                              let toRect = rect(forColumnIn: fk.to_table,
                                                column: fk.to_column,
                                                in: data)
                        else { continue }

                        let fromOnLeft = (fromRect.midX > toRect.midX)
                        let p0 = CGPoint(x: fromOnLeft ? fromRect.minX : fromRect.maxX,
                                         y: fromRect.midY)
                        let p3 = CGPoint(x: fromOnLeft ? toRect.maxX : toRect.minX,
                                         y: toRect.midY)
                        let dx = abs(p3.x - p0.x) * 0.5 + 30
                        let p1 = CGPoint(x: p0.x + (fromOnLeft ? -dx : dx), y: p0.y)
                        let p2 = CGPoint(x: p3.x + (fromOnLeft ?  dx : -dx), y: p3.y)
                        var path = Path()
                        path.move(to: p0)
                        path.addCurve(to: p3, control1: p1, control2: p2)
                        ctx.stroke(path, with: .color(.accentColor.opacity(0.85)),
                                   style: StrokeStyle(lineWidth: 1.5))

                        // Arrowhead at p3.
                        let dir = CGVector(dx: p3.x - p2.x, dy: p3.y - p2.y)
                        let len = max(0.001, hypot(dir.dx, dir.dy))
                        let nx = dir.dx / len, ny = dir.dy / len
                        let ah: CGFloat = 8
                        var head = Path()
                        head.move(to: p3)
                        head.addLine(to: CGPoint(x: p3.x - nx * ah - ny * ah * 0.5,
                                                 y: p3.y - ny * ah + nx * ah * 0.5))
                        head.addLine(to: CGPoint(x: p3.x - nx * ah + ny * ah * 0.5,
                                                 y: p3.y - ny * ah - nx * ah * 0.5))
                        head.closeSubpath()
                        ctx.fill(head, with: .color(.accentColor))

                        // Tiny dot at the FK source.
                        ctx.fill(Path(ellipseIn: CGRect(x: p0.x - 3, y: p0.y - 3,
                                                        width: 6, height: 6)),
                                 with: .color(.accentColor))
                    }
                }

                // Table cards.
                ForEach(data.tables) { table in
                    TableCard(table: table, width: cardWidth, rowHeight: rowHeight,
                              padding: cardPadding,
                              isReferenced: data.foreign_keys.contains(where: { $0.to_table == table.name }))
                        .position(positions[table.name] ?? .zero)
                        .gesture(dragGesture(for: table))
                }
            }
            .scaleEffect(zoom, anchor: .topLeading)
            .offset(pan)
            .frame(maxWidth: .infinity, maxHeight: .infinity, alignment: .topLeading)
            .background(Color(NSColor.textBackgroundColor))
            .clipped()
            .contentShape(Rectangle())
            .gesture(panGesture)
            .onAppear {
                canvasSize = geo.size
                if positions.isEmpty { layoutGrid(data: data) }
            }
            .onChange(of: geo.size) { _, newSize in canvasSize = newSize }
        }
        .toolbar {
            ToolbarItemGroup(placement: .automatic) {
                Button { zoom = max(0.5, zoom - 0.1) } label: { Image(systemName: "minus.magnifyingglass") }
                Text("\(Int(zoom * 100))%").monospacedDigit().frame(width: 50)
                Button { zoom = min(2.0, zoom + 0.1) } label: { Image(systemName: "plus.magnifyingglass") }
            }
        }
    }

    private func dragGesture(for table: DiagramTable) -> some Gesture {
        DragGesture()
            .onChanged { v in
                let start = dragStartPositions[table.name]
                          ?? positions[table.name]
                          ?? .zero
                if dragStartPositions[table.name] == nil {
                    dragStartPositions[table.name] = start
                }
                positions[table.name] = CGPoint(
                    x: start.x + v.translation.width  / zoom,
                    y: start.y + v.translation.height / zoom
                )
            }
            .onEnded { _ in
                dragStartPositions.removeValue(forKey: table.name)
            }
    }

    private var panGesture: some Gesture {
        DragGesture()
            .onChanged { v in
                pan = CGSize(width: panStart.width + v.translation.width,
                             height: panStart.height + v.translation.height)
            }
            .onEnded { _ in panStart = pan }
    }

    private func cardHeight(for table: DiagramTable) -> CGFloat {
        cardPadding * 2 + 22 + CGFloat(table.columns.count) * rowHeight
    }

    private func layoutGrid(data: DiagramData) {
        var x: CGFloat = 40
        var y: CGFloat = 40
        var rowMaxH: CGFloat = 0
        var col = 0
        for table in data.tables {
            positions[table.name] = CGPoint(
                x: x + cardWidth / 2,
                y: y + cardHeight(for: table) / 2
            )
            rowMaxH = max(rowMaxH, cardHeight(for: table))
            col += 1
            if col >= columnsPerRow {
                col = 0
                x = 40
                y += rowMaxH + cardGapY
                rowMaxH = 0
            } else {
                x += cardWidth + cardGapX
            }
        }
    }

    private func resetLayout() {
        guard let data = data else { return }
        positions.removeAll()
        layoutGrid(data: data)
        pan = .zero
        panStart = .zero
        zoom = 1.0
    }

    private func load() {
        loading = true
        error = nil
        guard let conn = connection else {
            loading = false
            error = "No active connection."
            return
        }
        if let d = conn.loadDiagram() {
            data = d
            positions.removeAll()
            layoutGrid(data: d)
        } else {
            error = ConnectionStore.lastError()
        }
        loading = false
    }

    /// Returns the absolute rect (in pre-transform canvas coordinates) of a
    /// specific column row inside the named table card. Used to anchor FK
    /// curves directly to the row, not to the card edge.
    private func rect(forColumnIn tableName: String, column: String,
                      in data: DiagramData) -> CGRect? {
        guard let table = data.tables.first(where: { $0.name == tableName }),
              let center = positions[tableName] else { return nil }
        let h = cardHeight(for: table)
        let originX = center.x - cardWidth / 2
        let originY = center.y - h / 2
        let columnIdx = table.columns.firstIndex(where: { $0.name == column }) ?? 0
        let y = originY + cardPadding + 22 + CGFloat(columnIdx) * rowHeight
        return CGRect(x: originX, y: y, width: cardWidth, height: rowHeight)
    }
}

private struct TableCard: View {
    let table: DiagramTable
    let width: CGFloat
    let rowHeight: CGFloat
    let padding: CGFloat
    var isReferenced: Bool

    var body: some View {
        VStack(alignment: .leading, spacing: 0) {
            HStack(spacing: 6) {
                Image(systemName: "tablecells.fill")
                    .foregroundStyle(.green)
                Text(table.name)
                    .font(.system(.body, design: .default).bold())
                Spacer()
                if isReferenced {
                    Image(systemName: "link")
                        .font(.caption)
                        .foregroundStyle(.secondary)
                }
            }
            .padding(.horizontal, padding)
            .frame(height: 22)

            Divider()

            ForEach(Array(table.columns.enumerated()), id: \.offset) { _, col in
                HStack(spacing: 6) {
                    Image(systemName: col.pk ? "key.fill" : "circle.dotted")
                        .foregroundStyle(col.pk ? .yellow : .secondary)
                        .font(.caption)
                        .frame(width: 12)
                    Text(col.name)
                        .font(.system(size: 12, design: .monospaced))
                    Spacer()
                    Text(col.type)
                        .font(.system(size: 11, design: .monospaced))
                        .foregroundStyle(.secondary)
                    if !col.nullable {
                        Text("NN")
                            .font(.system(size: 9, weight: .bold))
                            .foregroundStyle(.tertiary)
                    }
                }
                .padding(.horizontal, padding)
                .frame(height: rowHeight)
            }
        }
        .frame(width: width, alignment: .leading)
        .background(
            RoundedRectangle(cornerRadius: 8)
                .fill(Color(NSColor.controlBackgroundColor))
                .shadow(color: .black.opacity(0.18), radius: 6, x: 0, y: 2)
        )
        .overlay(
            RoundedRectangle(cornerRadius: 8)
                .stroke(Color(NSColor.separatorColor), lineWidth: 1)
        )
    }
}
