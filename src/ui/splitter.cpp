#include "splitter.h"

namespace pancakes::ui {

Splitter::Splitter(SplitterOrientation o, float initial_first_size)
    : orient_(o), first_size_(initial_first_size) {}

void Splitter::set_first(std::unique_ptr<Widget> w) {
    if (first_) {
        for (auto it = children().begin(); it != children().end(); ++it) {
            if (it->get() == first_) { remove_child(first_); break; }
        }
    }
    first_ = w.get();
    add_child(std::move(w));
    layout();
}

void Splitter::set_second(std::unique_ptr<Widget> w) {
    if (second_) {
        remove_child(second_);
    }
    second_ = w.get();
    add_child(std::move(w));
    layout();
}

void Splitter::layout() {
    Rect b = bounds();
    if (orient_ == SplitterOrientation::Horizontal) {
        if (first_size_ < min_first_) first_size_ = min_first_;
        if (b.w - first_size_ - divider_ < min_second_)
            first_size_ = std::max(min_first_, b.w - divider_ - min_second_);
        if (first_)  first_->set_frame({0, 0, first_size_, b.h});
        if (second_) second_->set_frame({first_size_ + divider_, 0,
                                         b.w - first_size_ - divider_, b.h});
    } else {
        if (first_size_ < min_first_) first_size_ = min_first_;
        if (b.h - first_size_ - divider_ < min_second_)
            first_size_ = std::max(min_first_, b.h - divider_ - min_second_);
        if (first_)  first_->set_frame({0, 0, b.w, first_size_});
        if (second_) second_->set_frame({0, first_size_ + divider_,
                                         b.w, b.h - first_size_ - divider_});
    }
}

void Splitter::draw(DrawContext& ctx, const Rect& clip) {
    Rect b = bounds();
    ctx.fill_rect(b, theme().bg);
    Rect div;
    if (orient_ == SplitterOrientation::Horizontal) {
        div = {first_size_, 0, divider_, b.h};
    } else {
        div = {0, first_size_, b.w, divider_};
    }
    ctx.fill_rect(div, hover_divider_ || dragging_ ? theme().border_strong
                                                   : theme().separator);
}

bool Splitter::point_on_divider(Point p) const {
    if (orient_ == SplitterOrientation::Horizontal) {
        return p.x >= first_size_ - 2 && p.x <= first_size_ + divider_ + 2;
    } else {
        return p.y >= first_size_ - 2 && p.y <= first_size_ + divider_ + 2;
    }
}

CursorType Splitter::cursor_at(Point p) const {
    if (point_on_divider(p)) {
        return orient_ == SplitterOrientation::Horizontal
                   ? CursorType::ResizeHorizontal
                   : CursorType::ResizeVertical;
    }
    return CursorType::Default;
}

void Splitter::on_mouse_down(const MouseEvent& e) {
    Point p{e.x, e.y};
    if (point_on_divider(p)) {
        dragging_ = true;
        drag_offset_ = orient_ == SplitterOrientation::Horizontal
                           ? (e.x - first_size_)
                           : (e.y - first_size_);
        if (host()) host()->capture_mouse(this);
    }
}

void Splitter::on_mouse_up(const MouseEvent& e) {
    if (dragging_) {
        dragging_ = false;
        if (host()) host()->release_mouse(this);
        invalidate();
    }
}

void Splitter::on_mouse_drag(const MouseEvent& e) {
    if (!dragging_) return;
    float v = orient_ == SplitterOrientation::Horizontal
                  ? (e.x - drag_offset_)
                  : (e.y - drag_offset_);
    set_first_size(v);
}

void Splitter::on_mouse_move(const MouseEvent& e) {
    bool on = point_on_divider({e.x, e.y});
    if (on != hover_divider_) {
        hover_divider_ = on;
        invalidate();
    }
}

void Splitter::set_first_size(float size) {
    first_size_ = size;
    layout();
    invalidate();
}

}  // namespace pancakes::ui
