#include "text_input.h"

#include "../util/string_util.h"

#include <algorithm>

namespace pancakes::ui {

TextInput::TextInput() {}

void TextInput::set_text(const std::string& s) {
    text_ = s;
    caret_ = (int)s.size();
    sel_anchor_ = caret_;
    invalidate();
}

void TextInput::notify_change() {
    if (on_change_) on_change_(text_);
}

std::string TextInput::display_text() const {
    if (!password_) return text_;
    std::string out;
    for (size_t i = 0; i < strings::utf8_codepoint_count(text_); ++i) out += "•";
    return out;
}

void TextInput::draw(DrawContext& ctx, const Rect& clip) {
    Rect b = bounds();
    bool active = focused();
    Color border = active ? theme().accent : theme().border;
    ctx.fill_rounded_rect(b, 4, theme().input_bg);
    ctx.stroke_rounded_rect(b.inset(0.5f, 0.5f), 4, border, active ? 1.5f : 1.0f);

    float pad = 6;
    std::string disp = display_text();
    float ascent = ctx.font_ascent(theme().font_size);
    float fh = ctx.font_height(theme().font_size);
    float ty = (b.h - fh) / 2 + ascent;

    if (text_.empty() && !placeholder_.empty()) {
        ctx.draw_text(placeholder_, pad, ty, theme().text_muted, theme().font_size);
    } else {
        // Selection.
        int a = sel_anchor_, c = caret_;
        if (a > c) std::swap(a, c);
        if (a != c) {
            std::string before = disp.substr(0, password_ ? 0 : a);
            std::string mid    = disp.substr(password_ ? 0 : a,
                                             password_ ? 0 : (c - a));
            float x0 = pad - scroll_x_ +
                       ctx.measure_text(disp.substr(0, a), theme().font_size);
            float x1 = pad - scroll_x_ +
                       ctx.measure_text(disp.substr(0, c), theme().font_size);
            ctx.fill_rect({x0, 4, std::max(2.0f, x1 - x0), b.h - 8},
                          Color::rgba(76, 141, 246, 80));
        }
        ctx.draw_text(disp, pad - scroll_x_, ty, theme().text, theme().font_size);
    }

    if (active && blink_on_) {
        float cx = pad - scroll_x_ +
                   ctx.measure_text(disp.substr(0, caret_), theme().font_size);
        ctx.fill_rect({cx, 5, 1.5f, b.h - 10}, theme().text);
    }
}

int TextInput::byte_at_x(float x) const {
    // Without measuring per-character widths via DrawContext (we don't have one
    // here), we approximate by stepping codepoints; layout in draw() will
    // refine. This is a reasonable fallback for click-to-position.
    float pad = 6;
    float xx = x - pad + scroll_x_;
    int b = 0;
    int count = 0;
    while (b < (int)text_.size()) {
        b = (int)strings::utf8_next(text_, b);
        ++count;
        // Assume 7px per glyph (roughly).
        if (count * 7.0f > xx) break;
    }
    return std::min(b, (int)text_.size());
}

float TextInput::x_at_byte(int /*b*/) const {
    return 0;  // Unused; draw() recomputes via measure_text.
}

void TextInput::on_mouse_down(const MouseEvent& e) {
    request_focus();
    int b = byte_at_x(e.x);
    caret_ = b;
    if (!e.mods.shift) sel_anchor_ = b;
    invalidate();
}

void TextInput::delete_range(int a, int b) {
    if (a > b) std::swap(a, b);
    text_.erase(text_.begin() + a, text_.begin() + b);
    caret_ = sel_anchor_ = a;
    notify_change();
    invalidate();
}

void TextInput::insert(const std::string& s) {
    text_.insert(caret_, s);
    caret_ += (int)s.size();
    sel_anchor_ = caret_;
    notify_change();
    invalidate();
}

void TextInput::scroll_to_caret(float view_w) {
    // Simple: keep caret roughly in view.
    if (caret_ < scroll_x_) scroll_x_ = (float)caret_;
}

void TextInput::on_key_down(const KeyEvent& e) {
    if (e.mods.primary()) {
        if (e.code == KeyCode::A) {
            sel_anchor_ = 0;
            caret_ = (int)text_.size();
            invalidate();
            return;
        }
        if (e.code == KeyCode::C || e.code == KeyCode::X) {
            int a = sel_anchor_, b = caret_;
            if (a > b) std::swap(a, b);
            std::string sel = text_.substr(a, b - a);
            if (!sel.empty() && host() && host()->window())
                host()->window()->set_clipboard_text(sel);
            if (e.code == KeyCode::X && a != b) delete_range(a, b);
            return;
        }
        if (e.code == KeyCode::V) {
            if (host() && host()->window()) {
                std::string s = host()->window()->get_clipboard_text();
                int a = sel_anchor_, b = caret_;
                if (a != b) { if (a > b) std::swap(a, b); delete_range(a, b); }
                if (!s.empty()) {
                    // Strip newlines.
                    std::string clean;
                    for (char c : s) if (c != '\n' && c != '\r') clean += c;
                    insert(clean);
                }
            }
            return;
        }
    }
    switch (e.code) {
        case KeyCode::Left:
            if (caret_ > 0) caret_ = (int)strings::utf8_prev(text_, caret_);
            if (!e.mods.shift) sel_anchor_ = caret_;
            invalidate();
            break;
        case KeyCode::Right:
            if (caret_ < (int)text_.size())
                caret_ = (int)strings::utf8_next(text_, caret_);
            if (!e.mods.shift) sel_anchor_ = caret_;
            invalidate();
            break;
        case KeyCode::Home:
            caret_ = 0;
            if (!e.mods.shift) sel_anchor_ = 0;
            invalidate();
            break;
        case KeyCode::End:
            caret_ = (int)text_.size();
            if (!e.mods.shift) sel_anchor_ = caret_;
            invalidate();
            break;
        case KeyCode::Backspace: {
            if (has_selection()) {
                int a = sel_anchor_, b = caret_;
                if (a > b) std::swap(a, b);
                delete_range(a, b);
            } else if (caret_ > 0) {
                int a = (int)strings::utf8_prev(text_, caret_);
                delete_range(a, caret_);
            }
            break;
        }
        case KeyCode::Delete: {
            if (has_selection()) {
                int a = sel_anchor_, b = caret_;
                if (a > b) std::swap(a, b);
                delete_range(a, b);
            } else if (caret_ < (int)text_.size()) {
                int b = (int)strings::utf8_next(text_, caret_);
                delete_range(caret_, b);
            }
            break;
        }
        case KeyCode::Return:
            if (on_submit_) on_submit_();
            break;
        default: break;
    }
}

void TextInput::on_text_input(const std::string& utf8) {
    if (utf8.empty()) return;
    if (utf8.size() == 1 && utf8[0] < 0x20) return;
    if (has_selection()) {
        int a = sel_anchor_, b = caret_;
        if (a > b) std::swap(a, b);
        delete_range(a, b);
    }
    insert(utf8);
}

void TextInput::on_focus_changed(bool f) {
    Widget::on_focus_changed(f);
    blink_on_ = true;
    if (f && host() && host()->window()) {
        ++blink_token_;
        int my = blink_token_;
        host()->window()->schedule_timer(530, [this, my]() {
            if (my != blink_token_) return;
            blink_on_ = !blink_on_;
            invalidate();
        });
    }
    invalidate();
}

}  // namespace pancakes::ui
