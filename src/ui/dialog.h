// In-window modal dialog. Drawn as a centered card with a dim backdrop. Not a
// real OS-level modal — we just intercept events while shown.
#pragma once

#include "widget.h"
#include <functional>
#include <string>

namespace pancakes::ui {

class Dialog : public Widget {
public:
    Dialog(std::string title, float content_w, float content_h);

    // Returns the inner content widget. Subclasses populate it with form
    // fields, etc.
    Widget* content() { return content_; }

    void set_on_dismiss(std::function<void()> fn) { on_dismiss_ = std::move(fn); }
    void dismiss();

    void layout() override;
    void draw(DrawContext& ctx, const Rect& clip) override;
    void on_mouse_down(const MouseEvent& e) override;
    void on_key_down(const KeyEvent& e) override;
    bool wants_focus() const override { return true; }

protected:
    Widget* content_ = nullptr;
    std::string title_;
    float content_w_;
    float content_h_;
    std::function<void()> on_dismiss_;
};

}  // namespace pancakes::ui
