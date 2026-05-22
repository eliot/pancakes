// Single-line text input field.
#pragma once

#include "widget.h"
#include <functional>
#include <string>

namespace pancakes::ui {

class TextInput : public Widget {
public:
    TextInput();

    void set_text(const std::string& s);
    const std::string& text() const { return text_; }
    void set_placeholder(const std::string& s) { placeholder_ = s; invalidate(); }
    void set_password(bool p) { password_ = p; invalidate(); }
    void set_on_change(std::function<void(const std::string&)> fn) {
        on_change_ = std::move(fn);
    }
    void set_on_submit(std::function<void()> fn) { on_submit_ = std::move(fn); }

    void draw(DrawContext& ctx, const Rect& clip) override;
    void on_mouse_down(const MouseEvent& e) override;
    void on_key_down(const KeyEvent& e) override;
    void on_text_input(const std::string& utf8) override;
    void on_focus_changed(bool focused) override;
    bool wants_focus() const override { return true; }
    CursorType cursor_at(Point) const override { return CursorType::IBeam; }

private:
    int caret_ = 0;     // byte position
    int sel_anchor_ = 0;
    std::string text_;
    std::string placeholder_;
    bool password_ = false;
    bool blink_on_ = true;
    int  blink_token_ = 0;
    float scroll_x_ = 0;
    std::function<void(const std::string&)> on_change_;
    std::function<void()> on_submit_;

    void notify_change();
    std::string display_text() const;
    int  byte_at_x(float x) const;
    float x_at_byte(int b) const;
    bool has_selection() const { return caret_ != sel_anchor_; }
    void delete_range(int a, int b);
    void insert(const std::string& s);
    void scroll_to_caret(float view_w);
};

}  // namespace pancakes::ui
