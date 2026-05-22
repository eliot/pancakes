#include "text_edit.h"

#include "../db/sql_lexer.h"
#include "../util/string_util.h"

#include <algorithm>
#include <cstdio>

namespace pancakes::ui {

TextEdit::TextEdit() {
    auto vs = std::make_unique<Scrollbar>(ScrollbarOrientation::Vertical);
    vscroll_ = vs.get();
    vs->set_on_change([this](float v) { scroll_y_ = v; invalidate(); });
    add_child(std::move(vs));

    auto hs = std::make_unique<Scrollbar>(ScrollbarOrientation::Horizontal);
    hscroll_ = hs.get();
    hs->set_on_change([this](float v) { scroll_x_ = v; invalidate(); });
    add_child(std::move(hs));

    recompute_lines();
}

void TextEdit::set_text(const std::string& s) {
    text_ = s;
    caret_ = {0, 0};
    sel_anchor_ = {0, 0};
    scroll_y_ = scroll_x_ = 0;
    recompute_lines();
    layout();
    if (on_change_) on_change_();
    invalidate();
}

void TextEdit::recompute_lines() {
    line_starts_.clear();
    line_starts_.push_back(0);
    for (size_t i = 0; i < text_.size(); ++i) {
        if (text_[i] == '\n') line_starts_.push_back((int)(i + 1));
    }
}

int TextEdit::byte_index(Pos p) const {
    if (p.line < 0) return 0;
    if (p.line >= (int)line_starts_.size())
        return (int)text_.size();
    int start = line_starts_[p.line];
    int end = (p.line + 1 < (int)line_starts_.size())
                  ? line_starts_[p.line + 1] - 1   // before \n
                  : (int)text_.size();
    return std::clamp(start + p.col_byte, start, end);
}

TextEdit::Pos TextEdit::pos_from_byte(int idx) const {
    idx = std::clamp(idx, 0, (int)text_.size());
    int lo = 0, hi = (int)line_starts_.size() - 1;
    while (lo < hi) {
        int mid = (lo + hi + 1) / 2;
        if (line_starts_[mid] <= idx) lo = mid;
        else hi = mid - 1;
    }
    return {lo, idx - line_starts_[lo]};
}

std::string TextEdit::selected_text() const {
    int a = anchor_byte();
    int b = caret_byte();
    if (a > b) std::swap(a, b);
    return text_.substr(a, b - a);
}

std::string TextEdit::current_statement_or_selection() const {
    if (has_selection()) return selected_text();
    int caret = byte_index(caret_);
    auto stmts = db::split_statements(text_);
    for (const auto& r : stmts) {
        if ((int)r.start <= caret && caret <= (int)r.end) {
            return strings::trim(text_.substr(r.start, r.end - r.start));
        }
    }
    return strings::trim(text_);
}

void TextEdit::replace_selection(const std::string& s) {
    int a = anchor_byte();
    int b = caret_byte();
    if (a > b) std::swap(a, b);
    if (a != b) delete_range(a, b);
    insert_text(s);
}

void TextEdit::delete_range(int a, int b) {
    if (a == b) return;
    if (a > b) std::swap(a, b);
    text_.erase(text_.begin() + a, text_.begin() + b);
    recompute_lines();
    Pos p = pos_from_byte(a);
    caret_ = sel_anchor_ = p;
    if (on_change_) on_change_();
    invalidate();
}

void TextEdit::insert_text(const std::string& s) {
    int caret = caret_byte();
    text_.insert(caret, s);
    recompute_lines();
    caret_ = sel_anchor_ = pos_from_byte(caret + (int)s.size());
    if (on_change_) on_change_();
    scroll_to_caret();
    invalidate();
}

void TextEdit::layout() {
    Rect b = bounds();
    float sw = theme().scrollbar_size;
    if (vscroll_) vscroll_->set_frame({b.w - sw, 0, sw, b.h - sw});
    if (hscroll_) hscroll_->set_frame({gutter_w_, b.h - sw, b.w - gutter_w_ - sw, sw});
}

TextEdit::Pos TextEdit::pos_from_xy(float x, float y) const {
    // Stub measure assumed; fonts are platform-dependent. We approximate with
    // a fixed advance: 7.6px per character at 13pt monospace.
    float row_h = theme().row_height;
    int line = std::clamp((int)((y - padding_ + scroll_y_) / row_h), 0,
                          (int)line_starts_.size() - 1);
    int start = line_starts_[line];
    int end = (line + 1 < (int)line_starts_.size())
                  ? line_starts_[line + 1] - 1
                  : (int)text_.size();
    float xx = x - gutter_w_ - padding_ + scroll_x_;
    int idx = start;
    while (idx < end) {
        size_t next = strings::utf8_next(text_, idx);
        // Estimate the glyph width: monospace char ~7.6px.
        float w = 7.6f;
        if (xx <= w / 2) break;
        xx -= w;
        idx = (int)next;
    }
    return {line, idx - start};
}

void TextEdit::xy_from_pos(Pos p, float& x, float& y) const {
    float row_h = theme().row_height;
    y = p.line * row_h + padding_ - scroll_y_;
    int start = line_starts_[std::clamp(p.line, 0, (int)line_starts_.size() - 1)];
    int idx = start;
    int end = start + p.col_byte;
    int chars = 0;
    while (idx < end) {
        idx = (int)strings::utf8_next(text_, idx);
        ++chars;
    }
    x = gutter_w_ + padding_ + chars * 7.6f - scroll_x_;
}

void TextEdit::set_caret(Pos p, bool extend) {
    caret_ = p;
    if (!extend) sel_anchor_ = p;
    scroll_to_caret();
    invalidate();
}

void TextEdit::scroll_to_caret() {
    Rect b = bounds();
    float row_h = theme().row_height;
    float caret_y = caret_.line * row_h;
    if (caret_y < scroll_y_) vscroll_->set_value(caret_y);
    else if (caret_y + row_h > scroll_y_ + b.h - theme().scrollbar_size)
        vscroll_->set_value(caret_y + row_h - (b.h - theme().scrollbar_size));

    int start = line_starts_[std::clamp(caret_.line, 0, (int)line_starts_.size() - 1)];
    int idx = start;
    int end = start + caret_.col_byte;
    int chars = 0;
    while (idx < end) {
        idx = (int)strings::utf8_next(text_, idx);
        ++chars;
    }
    float caret_x = chars * 7.6f;
    float view_w = b.w - gutter_w_ - padding_ * 2 - theme().scrollbar_size;
    if (caret_x < scroll_x_) hscroll_->set_value(caret_x);
    else if (caret_x > scroll_x_ + view_w) hscroll_->set_value(caret_x - view_w);
}

void TextEdit::draw(DrawContext& ctx, const Rect& clip) {
    Rect b = bounds();
    ctx.fill_rect(b, theme().editor_bg);

    float row_h = theme().row_height;
    int total_lines = (int)line_starts_.size();
    int first = std::max(0, (int)(scroll_y_ / row_h));
    int last = std::min(total_lines, (int)((scroll_y_ + b.h) / row_h) + 1);

    // Update scroll ranges based on content.
    float content_h = total_lines * row_h + padding_ * 2;
    vscroll_->set_range(content_h);
    vscroll_->set_viewport(b.h - theme().scrollbar_size);

    float max_chars = 0;
    for (int i = first; i < last; ++i) {
        int start = line_starts_[i];
        int end = (i + 1 < total_lines) ? line_starts_[i + 1] - 1 : (int)text_.size();
        int chars = 0;
        for (int j = start; j < end; j = (int)strings::utf8_next(text_, j)) ++chars;
        if (chars > max_chars) max_chars = (float)chars;
    }
    float content_w = max_chars * 7.6f + 80;
    hscroll_->set_range(content_w);
    hscroll_->set_viewport(b.w - gutter_w_ - theme().scrollbar_size);

    // Gutter.
    Rect gutter = {0, 0, gutter_w_, b.h};
    ctx.fill_rect(gutter, theme().panel_alt);
    ctx.fill_rect({gutter_w_ - 1, 0, 1, b.h}, theme().border);

    // Selection highlight (computed in bytes for the visible range).
    int sel_a = anchor_byte();
    int sel_b = caret_byte();
    if (sel_a > sel_b) std::swap(sel_a, sel_b);

    auto tokens = db::tokenize_sql(text_);
    size_t tok_i = 0;

    float ascent = ctx.font_ascent(theme().font_size_mono, /*monospace=*/true);
    float fh = ctx.font_height(theme().font_size_mono, true);

    for (int line = first; line < last; ++line) {
        float y = line * row_h + padding_ - scroll_y_;
        int start = line_starts_[line];
        int end = (line + 1 < total_lines) ? line_starts_[line + 1] - 1 : (int)text_.size();

        // Caret line highlight.
        if (line == caret_.line) {
            ctx.fill_rect({gutter_w_, y, b.w - gutter_w_ - theme().scrollbar_size, row_h},
                          Color::rgba(255, 255, 255, 8));
        }

        // Selection.
        if (sel_a < sel_b && sel_b > start && sel_a < end + 1) {
            int s0 = std::max(sel_a, start);
            int s1 = std::min(sel_b, end);
            int chars0 = 0, chars1 = 0;
            for (int j = start; j < s0; j = (int)strings::utf8_next(text_, j)) ++chars0;
            for (int j = start; j < s1; j = (int)strings::utf8_next(text_, j)) ++chars1;
            float x0 = gutter_w_ + padding_ + chars0 * 7.6f - scroll_x_;
            float x1 = gutter_w_ + padding_ + chars1 * 7.6f - scroll_x_;
            // Extend to end of line if selection crosses line break.
            if (sel_b > end) x1 = b.w - theme().scrollbar_size;
            ctx.fill_rect({x0, y, std::max(2.0f, x1 - x0), row_h},
                          Color::rgba(76, 141, 246, 80));
        }

        // Line number.
        char ln[16];
        std::snprintf(ln, sizeof(ln), "%d", line + 1);
        float lw = ctx.measure_text(ln, theme().font_size_small, false, true);
        ctx.draw_text(ln, gutter_w_ - 8 - lw, y + (row_h - fh) / 2 + ascent,
                      theme().text_muted, theme().font_size_small, false, true);

        // Text with syntax highlighting.
        // Find tokens overlapping this line.
        int chars = 0;
        int j = start;
        while (j < end) {
            // Find token covering j.
            while (tok_i + 1 < tokens.size() && (int)tokens[tok_i].end <= j) ++tok_i;
            const auto& tok = tokens[tok_i];
            int tok_end = std::min((int)tok.end, end);
            if (tok_end <= j) { ++j; continue; }

            std::string slice = text_.substr(j, tok_end - j);
            Color tc = theme().syn_identifier;
            switch (tok.kind) {
                case db::TokenKind::Keyword:    tc = theme().syn_keyword;    break;
                case db::TokenKind::String:     tc = theme().syn_string;     break;
                case db::TokenKind::Number:     tc = theme().syn_number;     break;
                case db::TokenKind::Comment:    tc = theme().syn_comment;    break;
                case db::TokenKind::Operator:   tc = theme().syn_operator;   break;
                case db::TokenKind::Identifier: tc = theme().syn_identifier; break;
                default: tc = theme().text;
            }
            float x = gutter_w_ + padding_ + chars * 7.6f - scroll_x_;
            float ty = y + (row_h - fh) / 2 + ascent;
            ctx.draw_text(slice, x, ty, tc, theme().font_size_mono, false, true);
            for (int k = j; k < tok_end; k = (int)strings::utf8_next(text_, k)) ++chars;
            j = tok_end;
        }
    }

    // Caret.
    if (focused() && blink_on_) {
        float cx, cy;
        xy_from_pos(caret_, cx, cy);
        ctx.fill_rect({cx, cy, 1.5f, row_h}, theme().text);
    }

    // Border.
    ctx.fill_rect({0, b.h - theme().scrollbar_size - 1,
                   b.w - theme().scrollbar_size, 1},
                  theme().separator);
}

void TextEdit::on_mouse_down(const MouseEvent& e) {
    request_focus();
    Pos p = pos_from_xy(e.x, e.y);
    set_caret(p, e.mods.shift);
    selecting_ = true;
    if (host()) host()->capture_mouse(this);
}

void TextEdit::on_mouse_drag(const MouseEvent& e) {
    if (!selecting_) return;
    Pos p = pos_from_xy(e.x, e.y);
    caret_ = p;
    invalidate();
}

void TextEdit::on_mouse_up(const MouseEvent& e) {
    if (selecting_) {
        selecting_ = false;
        if (host()) host()->release_mouse(this);
    }
}

void TextEdit::on_mouse_scroll(const MouseEvent& e) {
    if (!vscroll_) return;
    vscroll_->set_value(scroll_y_ - e.scroll_y * theme().row_height * 3);
    if (e.scroll_x != 0)
        hscroll_->set_value(scroll_x_ - e.scroll_x * 30);
}

void TextEdit::on_key_down(const KeyEvent& e) {
    auto move_left = [&](bool word) {
        Pos p = caret_;
        if (p.col_byte == 0 && p.line > 0) {
            p.line--;
            int s = line_starts_[p.line];
            int en = line_starts_[p.line + 1] - 1;
            p.col_byte = en - s;
        } else if (p.col_byte > 0) {
            int s = line_starts_[p.line];
            int b = (int)strings::utf8_prev(text_, s + p.col_byte);
            p.col_byte = b - s;
        }
        if (word) {
            // Skip non-word, then word.
            // Simple: jump to start of previous word.
            int idx = byte_index(p);
            while (idx > 0 && std::isspace((unsigned char)text_[idx - 1])) --idx;
            while (idx > 0 && (std::isalnum((unsigned char)text_[idx - 1]) ||
                               text_[idx - 1] == '_')) --idx;
            p = pos_from_byte(idx);
        }
        set_caret(p, e.mods.shift);
    };
    auto move_right = [&](bool word) {
        Pos p = caret_;
        int s = line_starts_[p.line];
        int en = (p.line + 1 < (int)line_starts_.size())
                     ? line_starts_[p.line + 1] - 1
                     : (int)text_.size();
        if (s + p.col_byte >= en && p.line + 1 < (int)line_starts_.size()) {
            p.line++;
            p.col_byte = 0;
        } else if (s + p.col_byte < en) {
            int b = (int)strings::utf8_next(text_, s + p.col_byte);
            p.col_byte = b - s;
        }
        if (word) {
            int idx = byte_index(p);
            while (idx < (int)text_.size() &&
                   (std::isalnum((unsigned char)text_[idx]) || text_[idx] == '_'))
                ++idx;
            while (idx < (int)text_.size() && std::isspace((unsigned char)text_[idx]))
                ++idx;
            p = pos_from_byte(idx);
        }
        set_caret(p, e.mods.shift);
    };

    if (e.mods.primary()) {
        if (e.code == KeyCode::A) {
            sel_anchor_ = {0, 0};
            caret_ = pos_from_byte((int)text_.size());
            invalidate();
            return;
        }
        if (e.code == KeyCode::C || e.code == KeyCode::X) {
            std::string s = selected_text();
            if (!s.empty() && host() && host()->window()) {
                host()->window()->set_clipboard_text(s);
            }
            if (e.code == KeyCode::X && has_selection()) {
                int a = anchor_byte();
                int b = caret_byte();
                delete_range(a, b);
            }
            return;
        }
        if (e.code == KeyCode::V) {
            if (host() && host()->window()) {
                std::string s = host()->window()->get_clipboard_text();
                if (has_selection()) {
                    int a = anchor_byte();
                    int b = caret_byte();
                    if (a > b) std::swap(a, b);
                    delete_range(a, b);
                }
                if (!s.empty()) insert_text(s);
            }
            return;
        }
        if (e.code == KeyCode::Return) {
            if (on_run_) on_run_();
            return;
        }
    }

    switch (e.code) {
        case KeyCode::Left:  move_left(e.mods.alt || e.mods.ctrl);  return;
        case KeyCode::Right: move_right(e.mods.alt || e.mods.ctrl); return;
        case KeyCode::Up: {
            Pos p = caret_;
            if (p.line > 0) {
                p.line--;
                int s = line_starts_[p.line];
                int en = line_starts_[p.line + 1] - 1;
                p.col_byte = std::min(p.col_byte, en - s);
            }
            set_caret(p, e.mods.shift);
            return;
        }
        case KeyCode::Down: {
            Pos p = caret_;
            if (p.line + 1 < (int)line_starts_.size()) {
                p.line++;
                int s = line_starts_[p.line];
                int en = (p.line + 1 < (int)line_starts_.size())
                             ? line_starts_[p.line + 1] - 1
                             : (int)text_.size();
                p.col_byte = std::min(p.col_byte, en - s);
            }
            set_caret(p, e.mods.shift);
            return;
        }
        case KeyCode::Home: {
            Pos p = caret_;
            p.col_byte = 0;
            set_caret(p, e.mods.shift);
            return;
        }
        case KeyCode::End: {
            Pos p = caret_;
            int s = line_starts_[p.line];
            int en = (p.line + 1 < (int)line_starts_.size())
                         ? line_starts_[p.line + 1] - 1
                         : (int)text_.size();
            p.col_byte = en - s;
            set_caret(p, e.mods.shift);
            return;
        }
        case KeyCode::Backspace: {
            if (has_selection()) {
                int a = anchor_byte(), b = caret_byte();
                if (a > b) std::swap(a, b);
                delete_range(a, b);
            } else {
                int b = caret_byte();
                if (b > 0) {
                    int a = (int)strings::utf8_prev(text_, b);
                    delete_range(a, b);
                }
            }
            return;
        }
        case KeyCode::Delete: {
            if (has_selection()) {
                int a = anchor_byte(), b = caret_byte();
                if (a > b) std::swap(a, b);
                delete_range(a, b);
            } else {
                int b = caret_byte();
                if (b < (int)text_.size()) {
                    int e2 = (int)strings::utf8_next(text_, b);
                    delete_range(b, e2);
                }
            }
            return;
        }
        case KeyCode::Return: {
            if (has_selection()) {
                int a = anchor_byte(), b = caret_byte();
                if (a > b) std::swap(a, b);
                delete_range(a, b);
            }
            insert_text("\n");
            return;
        }
        case KeyCode::Tab: {
            if (has_selection()) {
                int a = anchor_byte(), b = caret_byte();
                if (a > b) std::swap(a, b);
                delete_range(a, b);
            }
            insert_text("    ");
            return;
        }
        default: break;
    }
}

void TextEdit::on_text_input(const std::string& utf8) {
    if (utf8.empty()) return;
    if (utf8.size() == 1 && utf8[0] < 0x20 && utf8[0] != '\n' && utf8[0] != '\t')
        return;
    if (has_selection()) {
        int a = anchor_byte(), b = caret_byte();
        if (a > b) std::swap(a, b);
        delete_range(a, b);
    }
    insert_text(utf8);
}

void TextEdit::on_focus_changed(bool focused) {
    Widget::on_focus_changed(focused);
    blink_on_ = true;
    if (focused && host() && host()->window()) {
        ++blink_token_;
        int my_token = blink_token_;
        host()->window()->schedule_timer(530, [this, my_token]() {
            if (my_token != blink_token_) return;
            blink_on_ = !blink_on_;
            invalidate();
            // Re-arm.
            if (host() && host()->window()) {
                int t = my_token;
                host()->window()->schedule_timer(530, [this, t]() {
                    if (t != blink_token_) return;
                    blink_on_ = !blink_on_;
                    invalidate();
                    on_focus_changed(true);  // chain
                });
            }
        });
    }
    invalidate();
}

CursorType TextEdit::cursor_at(Point p) const {
    if (p.x > gutter_w_) return CursorType::IBeam;
    return CursorType::Default;
}

}  // namespace pancakes::ui
