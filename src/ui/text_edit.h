// Multi-line text editor with monospace font, syntax highlighting, line
// numbers, basic clipboard, undo, and selection. Tailored for SQL but works
// as a general-purpose text editor.
#pragma once

#include "scrollbar.h"
#include "widget.h"
#include <functional>
#include <string>
#include <vector>

namespace pancakes::ui {

class TextEdit : public Widget {
public:
    TextEdit();

    void set_text(const std::string& s);
    const std::string& text() const { return text_; }

    // Returns the SQL statement under or just before the caret, or the
    // selection if non-empty. Used by the toolbar's Run button.
    std::string current_statement_or_selection() const;
    bool has_selection() const {
        return sel_anchor_.line != caret_.line ||
               sel_anchor_.col_byte != caret_.col_byte;
    }
    std::string selected_text() const;
    void replace_selection(const std::string& s);

    void set_on_run(std::function<void()> fn) { on_run_ = std::move(fn); }
    void set_on_change(std::function<void()> fn) { on_change_ = std::move(fn); }

    void layout() override;
    void draw(DrawContext& ctx, const Rect& clip) override;
    void on_mouse_down(const MouseEvent& e) override;
    void on_mouse_drag(const MouseEvent& e) override;
    void on_mouse_up(const MouseEvent& e) override;
    void on_mouse_scroll(const MouseEvent& e) override;
    void on_key_down(const KeyEvent& e) override;
    void on_text_input(const std::string& utf8) override;
    bool wants_focus() const override { return true; }
    void on_focus_changed(bool focused) override;
    CursorType cursor_at(Point p) const override;

private:
    struct Pos { int line; int col_byte; };

    void recompute_lines();
    void scroll_to_caret();
    Pos pos_from_xy(float x, float y) const;
    void xy_from_pos(Pos p, float& x, float& y) const;
    int  byte_index(Pos p) const;
    Pos  pos_from_byte(int idx) const;
    int  caret_byte() const { return byte_index(caret_); }
    int  anchor_byte() const { return byte_index(sel_anchor_); }
    void set_caret(Pos p, bool extend);
    void delete_range(int a, int b);
    void insert_text(const std::string& s);

    std::string text_;
    std::vector<int> line_starts_;        // byte offsets of each line start
    Pos caret_      = {0, 0};
    Pos sel_anchor_ = {0, 0};

    Scrollbar* vscroll_ = nullptr;
    Scrollbar* hscroll_ = nullptr;
    float scroll_y_ = 0;
    float scroll_x_ = 0;

    bool selecting_ = false;
    bool blink_on_  = true;
    int  blink_token_ = 0;

    float gutter_w_  = 50.0f;
    float padding_   = 6.0f;

    std::function<void()> on_run_;
    std::function<void()> on_change_;
};

}  // namespace pancakes::ui
