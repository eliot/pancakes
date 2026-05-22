// A two-pane splitter with a draggable divider. The two child widgets occupy
// either side; the divider is a 6px gutter the user can drag.
#pragma once

#include "widget.h"

namespace pancakes::ui {

enum class SplitterOrientation { Horizontal, Vertical };

class Splitter : public Widget {
public:
    Splitter(SplitterOrientation o, float initial_first_size = 250.0f);

    void set_first(std::unique_ptr<Widget> w);
    void set_second(std::unique_ptr<Widget> w);
    Widget* first() const { return first_; }
    Widget* second() const { return second_; }

    void layout() override;
    void draw(DrawContext& ctx, const Rect& clip) override;
    void on_mouse_down(const MouseEvent& e) override;
    void on_mouse_drag(const MouseEvent& e) override;
    void on_mouse_up(const MouseEvent& e) override;
    void on_mouse_move(const MouseEvent& e) override;
    bool absorbs_mouse() const override { return hover_divider_; }
    CursorType cursor_at(Point p) const override;

    void set_first_size(float size);
    float first_size() const { return first_size_; }

private:
    bool point_on_divider(Point p) const;

    SplitterOrientation orient_;
    float first_size_;
    float min_first_  = 120.0f;
    float min_second_ = 120.0f;
    float divider_   = 5.0f;

    Widget* first_  = nullptr;
    Widget* second_ = nullptr;

    bool dragging_ = false;
    bool hover_divider_ = false;
    float drag_offset_ = 0;
};

}  // namespace pancakes::ui
