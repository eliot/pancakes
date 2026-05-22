#include "scrollbar.h"

#include <algorithm>

namespace pancakes::ui {

Scrollbar::Scrollbar(ScrollbarOrientation o) : orient_(o) {}

void Scrollbar::set_value(float v) {
    float maxv = std::max(0.0f, total_ - viewport_);
    v = std::clamp(v, 0.0f, maxv);
    if (v != value_) {
        value_ = v;
        if (on_change_) on_change_(v);
        invalidate();
    }
}

Rect Scrollbar::thumb_rect() const {
    Rect b = bounds();
    if (total_ <= viewport_ || total_ <= 0) return {0, 0, 0, 0};
    float frac_size = std::max(0.1f, viewport_ / total_);
    float frac_pos  = total_ > 0 ? value_ / total_ : 0;
    if (orient_ == ScrollbarOrientation::Vertical) {
        float h = std::max(20.0f, b.h * frac_size);
        float y = frac_pos * b.h;
        if (y + h > b.h) y = b.h - h;
        return {b.x + 2, b.y + y, b.w - 4, h};
    } else {
        float w = std::max(20.0f, b.w * frac_size);
        float x = frac_pos * b.w;
        if (x + w > b.w) x = b.w - w;
        return {b.x + x, b.y + 2, w, b.h - 4};
    }
}

void Scrollbar::draw(DrawContext& ctx, const Rect& clip) {
    if (total_ <= viewport_) return;
    Rect t = thumb_rect();
    Color tc = theme().border_strong;
    if (dragging_) tc = theme().accent;
    else if (hovered_) tc = theme().text_muted;
    ctx.fill_rounded_rect(t, std::min(t.w, t.h) / 2, tc);
}

void Scrollbar::on_mouse_down(const MouseEvent& e) {
    Rect t = thumb_rect();
    Point p{e.x, e.y};
    if (t.contains(p.x, p.y)) {
        dragging_ = true;
        drag_offset_ = orient_ == ScrollbarOrientation::Vertical
                           ? (e.y - t.y)
                           : (e.x - t.x);
        if (host()) host()->capture_mouse(this);
        invalidate();
    } else {
        // Page jump.
        float page = viewport_;
        if (orient_ == ScrollbarOrientation::Vertical) {
            if (e.y < t.y) set_value(value_ - page);
            else           set_value(value_ + page);
        } else {
            if (e.x < t.x) set_value(value_ - page);
            else           set_value(value_ + page);
        }
    }
}

void Scrollbar::on_mouse_drag(const MouseEvent& e) {
    if (!dragging_) return;
    Rect b = bounds();
    if (orient_ == ScrollbarOrientation::Vertical) {
        float pos = e.y - drag_offset_ - b.y;
        if (b.h > 0) set_value(pos / b.h * total_);
    } else {
        float pos = e.x - drag_offset_ - b.x;
        if (b.w > 0) set_value(pos / b.w * total_);
    }
}

void Scrollbar::on_mouse_up(const MouseEvent& e) {
    if (dragging_) {
        dragging_ = false;
        if (host()) host()->release_mouse(this);
        invalidate();
    }
}

}  // namespace pancakes::ui
