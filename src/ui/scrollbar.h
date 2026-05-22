// Lightweight overlay scrollbar. Owners drive it by setting `range`,
// `viewport`, and `value`; the scrollbar invokes `on_change` when dragged.
#pragma once

#include "widget.h"
#include <functional>

namespace pancakes::ui {

enum class ScrollbarOrientation { Vertical, Horizontal };

class Scrollbar : public Widget {
public:
    explicit Scrollbar(ScrollbarOrientation o);

    void set_range(float total) { total_ = total; invalidate(); }
    void set_viewport(float v)  { viewport_ = v; invalidate(); }
    void set_value(float v);
    float value() const { return value_; }
    void set_on_change(std::function<void(float)> fn) { on_change_ = std::move(fn); }

    void draw(DrawContext& ctx, const Rect& clip) override;
    void on_mouse_down(const MouseEvent& e) override;
    void on_mouse_drag(const MouseEvent& e) override;
    void on_mouse_up(const MouseEvent& e) override;
    void on_mouse_enter() override { hovered_ = true; invalidate(); }
    void on_mouse_leave() override { hovered_ = false; invalidate(); }

private:
    Rect thumb_rect() const;

    ScrollbarOrientation orient_;
    float total_ = 0;
    float viewport_ = 0;
    float value_ = 0;
    bool dragging_ = false;
    bool hovered_ = false;
    float drag_offset_ = 0;
    std::function<void(float)> on_change_;
};

}  // namespace pancakes::ui
