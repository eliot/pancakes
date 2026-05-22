import SwiftUI
import AppKit

// SQL editor backed by NSTextView for proper monospaced editing and clipboard
// support. We do lightweight syntax highlighting on edit.
struct SQLEditor: NSViewRepresentable {
    @Binding var text: String
    var onRun: () -> Void
    // Read the current font size lazily so changes propagate via re-render.
    @AppStorage(FontSize.key) private var storedFontSize: Double = FontSize.defaultSize

    private var fontSize: Double {
        // Coerce 0 (the default UserDefaults value) up to the design default.
        storedFontSize == 0 ? FontSize.defaultSize : storedFontSize
    }

    func makeNSView(context: Context) -> NSScrollView {
        let scrollView = NSTextView.scrollableTextView()
        guard let textView = scrollView.documentView as? NSTextView else { return scrollView }

        textView.delegate = context.coordinator
        textView.isAutomaticQuoteSubstitutionEnabled = false
        textView.isAutomaticDashSubstitutionEnabled = false
        textView.isAutomaticTextReplacementEnabled = false
        textView.isAutomaticSpellingCorrectionEnabled = false
        textView.isContinuousSpellCheckingEnabled = false
        textView.isGrammarCheckingEnabled = false
        textView.isRichText = false
        textView.allowsUndo = true
        textView.font = NSFont.monospacedSystemFont(ofSize: CGFloat(fontSize),
                                                    weight: .regular)
        textView.textContainerInset = NSSize(width: 8, height: 8)
        textView.usesFindBar = true
        textView.isIncrementalSearchingEnabled = true
        textView.string = text

        scrollView.hasVerticalScroller = true
        scrollView.hasHorizontalScroller = false

        // Linked notification for ⌘↩ comes through the global Run command;
        // additionally, intercept ⌘↩ here so it works even when the editor
        // owns first-responder focus.
        textView.addLocalMonitor(eventTypes: [.keyDown]) { event in
            // ⌘↩ runs while editing.
            if event.modifierFlags.contains(.command) &&
               event.keyCode == 36 /* return */ {
                context.coordinator.parent.onRun()
                return nil
            }
            // F5 also runs (familiar from SSMS / many DB tools). Without any
            // modifier so it doesn't fight Mission Control's ⌃F5.
            if event.keyCode == 96 /* F5 */ &&
               event.modifierFlags.intersection(.deviceIndependentFlagsMask).isEmpty {
                context.coordinator.parent.onRun()
                return nil
            }
            return event
        }

        context.coordinator.applyHighlighting(to: textView)
        return scrollView
    }

    func updateNSView(_ scrollView: NSScrollView, context: Context) {
        guard let textView = scrollView.documentView as? NSTextView else { return }
        // Refresh the coordinator's reference to `self` so its delegate
        // callbacks (which capture closures on `parent`) see the latest
        // binding/onRun.
        context.coordinator.parent = self

        // If the font size changed externally, re-apply highlighting so the
        // attribute pass updates the on-screen size. We always set
        // `textView.font` first so newly-typed text picks up the new size
        // before any highlighting runs.
        let newFont = NSFont.monospacedSystemFont(ofSize: CGFloat(fontSize),
                                                  weight: .regular)
        let fontChanged = textView.font?.pointSize != newFont.pointSize
        if fontChanged {
            textView.font = newFont
            context.coordinator.applyHighlighting(to: textView)
        }

        // Only push the binding's value into the NSTextView when we *know*
        // it changed externally — i.e., it differs from the last value we
        // synced. Comparing against `textView.string` instead would clobber
        // mid-typing edits whenever an unrelated SwiftUI re-render fires
        // before the binding's update has propagated back.
        if text != context.coordinator.lastSyncedText {
            let sel = textView.selectedRange()
            textView.string = text
            textView.setSelectedRange(NSRange(location: min(sel.location, text.utf16.count),
                                              length: 0))
            context.coordinator.lastSyncedText = text
            context.coordinator.applyHighlighting(to: textView)
        }
    }

    func makeCoordinator() -> Coordinator { Coordinator(self) }

    final class Coordinator: NSObject, NSTextViewDelegate {
        var parent: SQLEditor
        // The most recent text content this coordinator either received from
        // the binding (in updateNSView) or echoed up to the binding (in
        // textDidChange). Used to decide whether a binding-side change is a
        // genuine external edit or just the echo of our own keystroke.
        var lastSyncedText: String

        init(_ parent: SQLEditor) {
            self.parent = parent
            self.lastSyncedText = parent.text
        }

        func textDidChange(_ notification: Notification) {
            guard let tv = notification.object as? NSTextView else { return }
            let s = tv.string
            lastSyncedText = s
            parent.text = s
            applyHighlighting(to: tv)
        }

        func applyHighlighting(to tv: NSTextView) {
            guard let storage = tv.textStorage else { return }
            let full = NSRange(location: 0, length: storage.length)
            let size = CGFloat(parent.fontSize)
            let baseFont = NSFont.monospacedSystemFont(ofSize: size, weight: .regular)
            storage.beginEditing()
            storage.setAttributes([
                .font: baseFont,
                .foregroundColor: NSColor.labelColor,
            ], range: full)

            let s = tv.string as NSString
            for token in tokenize(s as String) {
                let range = NSRange(location: token.start,
                                    length: token.end - token.start)
                if range.location + range.length > storage.length { continue }
                let color: NSColor
                switch token.kind {
                case .keyword:    color = NSColor.systemPink
                case .string:     color = NSColor.systemRed
                case .number:     color = NSColor.systemBlue
                case .comment:    color = NSColor.secondaryLabelColor
                case .identifier: color = NSColor.labelColor
                case .op:         color = NSColor.labelColor
                case .punct:      color = NSColor.labelColor
                case .ws, .unknown: continue
                }
                storage.addAttribute(.foregroundColor, value: color, range: range)
                if token.kind == .keyword {
                    storage.addAttribute(.font,
                                         value: NSFont.monospacedSystemFont(ofSize: size, weight: .semibold),
                                         range: range)
                }
            }
            storage.endEditing()
        }
    }
}

// Lightweight SQL tokenizer mirroring the C++ side.
fileprivate enum SQLTokenKind { case ws, comment, keyword, identifier, number, string, op, punct, unknown }
fileprivate struct SQLToken {
    let kind: SQLTokenKind
    let start: Int
    let end: Int
}

fileprivate let sqlKeywords: Set<String> = [
    "ABORT","ACTION","ADD","AFTER","ALL","ALTER","ANALYZE","AND","AS","ASC","ATTACH","AUTOINCREMENT",
    "BEFORE","BEGIN","BETWEEN","BIGINT","BINARY","BLOB","BOOL","BOOLEAN","BY",
    "CASCADE","CASE","CAST","CHAR","CHARACTER","CHECK","COLLATE","COLUMN","COMMIT","CONFLICT",
    "CONSTRAINT","CREATE","CROSS","CURRENT","CURRENT_DATE","CURRENT_TIME","CURRENT_TIMESTAMP",
    "DATABASE","DATE","DATETIME","DECIMAL","DECLARE","DEFAULT","DEFERRABLE","DEFERRED","DELETE",
    "DESC","DESCRIBE","DETACH","DISTINCT","DOUBLE","DROP",
    "EACH","ELSE","END","ENUM","ESCAPE","EXCEPT","EXCLUSIVE","EXISTS","EXPLAIN",
    "FAIL","FALSE","FETCH","FIRST","FLOAT","FOR","FOREIGN","FROM","FULL",
    "GENERATED","GLOB","GROUP","HAVING",
    "IF","IGNORE","IMMEDIATE","IN","INDEX","INDEXED","INITIALLY","INNER","INSERT","INSTEAD",
    "INT","INT2","INT8","INTEGER","INTERSECT","INTERVAL","INTO","IS","ISNULL",
    "JOIN","KEY","LAST","LEFT","LIKE","LIMIT",
    "MATCH","NATURAL","NO","NOT","NOTHING","NOTNULL","NULL","NULLS","NUMERIC",
    "OF","OFFSET","ON","OR","ORDER","OUTER","OVER",
    "PARTITION","PLAN","PRAGMA","PRIMARY",
    "QUERY","RAISE","RANGE","REAL","RECURSIVE","REFERENCES","REGEXP","REINDEX","RELEASE",
    "RENAME","REPLACE","RESTRICT","RETURNING","RIGHT","ROLLBACK","ROW","ROWS",
    "SAVEPOINT","SCHEMA","SELECT","SERIAL","SET","SMALLINT","SOME",
    "TABLE","TEMP","TEMPORARY","TEXT","THEN","TIME","TIMESTAMP","TINYINT","TO","TRANSACTION","TRIGGER","TRUE","TYPE",
    "UNION","UNIQUE","UNKNOWN","UPDATE","USING",
    "VACUUM","VALUES","VARCHAR","VIEW","VIRTUAL",
    "WHEN","WHERE","WINDOW","WITH","WITHOUT",
]

// Tokenize SQL into UTF-16-offset ranges so the resulting `start` / `end`
// values can be passed directly to NSRange (NSTextStorage indexes by UTF-16
// units, not bytes). Operating on `s.utf8` like the original implementation
// produced wrong ranges as soon as any non-ASCII character (smart quotes,
// accented identifiers, comments containing en/em-dashes) shifted the
// byte/UTF-16 alignment.
fileprivate func tokenize(_ s: String) -> [SQLToken] {
    var tokens: [SQLToken] = []
    let units = Array(s.utf16)
    var i = 0
    let n = units.count

    while i < n {
        let start = i
        let c = units[i]

        // ASCII whitespace.
        if c == 0x20 || c == 0x09 || c == 0x0A || c == 0x0D {
            while i < n {
                let cc = units[i]
                if !(cc == 0x20 || cc == 0x09 || cc == 0x0A || cc == 0x0D) { break }
                i += 1
            }
            tokens.append(SQLToken(kind: .ws, start: start, end: i))
            continue
        }
        // Line comment.
        if c == 0x2D /* - */ && i + 1 < n && units[i + 1] == 0x2D {
            while i < n && units[i] != 0x0A { i += 1 }
            tokens.append(SQLToken(kind: .comment, start: start, end: i))
            continue
        }
        // Block comment.
        if c == 0x2F /* / */ && i + 1 < n && units[i + 1] == 0x2A {
            i += 2
            while i + 1 < n && !(units[i] == 0x2A && units[i + 1] == 0x2F) { i += 1 }
            if i + 1 < n { i += 2 } else { i = n }
            tokens.append(SQLToken(kind: .comment, start: start, end: i))
            continue
        }
        // String literal (' or `) / quoted identifier (").
        if c == 0x27 || c == 0x22 || c == 0x60 {
            let q = c
            i += 1
            while i < n {
                let cc = units[i]
                if cc == q {
                    // Doubled quote inside a literal escapes itself.
                    if i + 1 < n && units[i + 1] == q { i += 2; continue }
                    i += 1
                    break
                }
                if cc == 0x5C /* \ */ && i + 1 < n { i += 2 } else { i += 1 }
            }
            tokens.append(SQLToken(kind: c == 0x22 ? .identifier : .string,
                                   start: start, end: i))
            continue
        }
        // Number — leading digit or `.` followed by a digit.
        if isAsciiDigit16(c) ||
           (c == 0x2E && i + 1 < n && isAsciiDigit16(units[i + 1])) {
            while i < n && isNumberChar16(units[i]) { i += 1 }
            tokens.append(SQLToken(kind: .number, start: start, end: i))
            continue
        }
        // Identifier or keyword.
        if isIdentStart16(c) {
            while i < n && isIdentCont16(units[i]) { i += 1 }
            let slice = Array(units[start..<i])
            let word = String(utf16CodeUnits: slice, count: slice.count)
            let kind: SQLTokenKind = sqlKeywords.contains(word.uppercased())
                ? .keyword : .identifier
            tokens.append(SQLToken(kind: kind, start: start, end: i))
            continue
        }
        // Operator run.
        if isOpChar16(c) {
            while i < n && isOpChar16(units[i]) { i += 1 }
            tokens.append(SQLToken(kind: .op, start: start, end: i))
            continue
        }
        // Anything else: punctuation. Advance one UTF-16 unit; if `c` was the
        // high half of a surrogate pair, the low half also lands as `.punct`
        // — consistent with how the editor will treat the character.
        i += 1
        tokens.append(SQLToken(kind: .punct, start: start, end: i))
    }
    return tokens
}

fileprivate func isAsciiDigit16(_ c: UInt16) -> Bool {
    return c >= 0x30 && c <= 0x39
}
fileprivate func isAsciiAlpha16(_ c: UInt16) -> Bool {
    return (c >= 0x41 && c <= 0x5A) || (c >= 0x61 && c <= 0x7A)
}
fileprivate func isIdentStart16(_ c: UInt16) -> Bool {
    return isAsciiAlpha16(c) || c == 0x5F  // _
}
fileprivate func isIdentCont16(_ c: UInt16) -> Bool {
    return isIdentStart16(c) || isAsciiDigit16(c)
}
fileprivate func isNumberChar16(_ c: UInt16) -> Bool {
    return isAsciiDigit16(c) ||
           c == 0x2E /* . */ || c == 0x65 /* e */ || c == 0x45 /* E */ ||
           c == 0x2B /* + */ || c == 0x2D /* - */
}
fileprivate func isOpChar16(_ c: UInt16) -> Bool {
    switch c {
    case 0x2B, 0x2D, 0x2A, 0x2F, 0x25,  // + - * / %
         0x3C, 0x3E, 0x3D, 0x21,        // < > = !
         0x7C, 0x26, 0x5E, 0x7E:        // | & ^ ~
        return true
    default: return false
    }
}

// Local monitor helper: only fires while the text view is first responder.
fileprivate extension NSView {
    func addLocalMonitor(eventTypes: NSEvent.EventTypeMask,
                         handler: @escaping (NSEvent) -> NSEvent?) {
        NSEvent.addLocalMonitorForEvents(matching: eventTypes) { [weak self] event in
            guard let self = self else { return event }
            if event.window === self.window,
               self.window?.firstResponder === self ||
               self.window?.firstResponder === (self as? NSTextView) {
                return handler(event)
            }
            return event
        }
    }
}
