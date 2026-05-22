#pragma once

#include "widget.h"
#include <functional>
#include <string>

namespace pancakes::ui {

enum class ButtonStyle { Primary, Secondary, Toolbar };

class Button : public Widget {
public:
    Button(std::string label, std::function<void()> on_click,
           ButtonStyle style = ButtonStyle::Secondary);

    void set_label(std::string s);
    const std::string& label() const { return label_; }
    void set_enabled(bool e);
    bool enabled() const { return enabled_; }

    void draw(DrawContext& ctx, const Rect& clip) override;
    void on_mouse_down(const MouseEvent& e) override;
    void on_mouse_up(const MouseEvent& e) override;
    void on_mouse_enter() override;
    void on_mouse_leave() override;
    CursorType cursor_at(Point) const override {
        return enabled_ ? CursorType::Pointer : CursorType::Default;
    }

private:
    std::string label_;
    std::function<void()> on_click_;
    ButtonStyle style_;
    bool enabled_ = true;
    bool hovered_ = false;
    bool pressed_ = false;
};

}  // namespace pancakes::ui
