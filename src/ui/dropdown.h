// Simple dropdown / combo box for picking among a fixed set of choices.
// We render the popup inline below the button rather than as a real popup
// window, since we don't need cross-platform popup-window plumbing yet.
#pragma once

#include "widget.h"
#include <functional>
#include <string>
#include <vector>

namespace pancakes::ui {

class Dropdown : public Widget {
public:
    Dropdown();

    void set_options(std::vector<std::string> opts);
    void set_selected_index(int i);
    int  selected_index() const { return selected_; }
    const std::string& selected_text() const;

    void set_on_change(std::function<void(int)> fn) { on_change_ = std::move(fn); }

    void draw(DrawContext& ctx, const Rect& clip) override;
    void on_mouse_down(const MouseEvent& e) override;
    void on_mouse_move(const MouseEvent& e) override;
    void on_mouse_leave() override;
    void on_key_down(const KeyEvent& e) override;
    bool wants_focus() const override { return true; }
    CursorType cursor_at(Point) const override { return CursorType::Pointer; }

    bool absorbs_mouse() const override { return true; }

private:
    std::vector<std::string> opts_;
    int selected_ = -1;
    bool open_ = false;
    int  hover_ = -1;
    std::function<void(int)> on_change_;
};

}  // namespace pancakes::ui
