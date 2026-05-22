#include "widget.h"

namespace pancakes::ui {

namespace {
Theme& global_theme() {
    static Theme t;
    return t;
}
}  // namespace

const Theme& theme() { return global_theme(); }
Theme& mutable_theme() { return global_theme(); }

void Widget::add_child(std::unique_ptr<Widget> child) {
    child->parent_ = this;
    if (host_) child->set_host(host_);
    children_.emplace_back(std::move(child));
}

void Widget::remove_child(Widget* child) {
    for (auto it = children_.begin(); it != children_.end(); ++it) {
        if (it->get() == child) {
            children_.erase(it);
            return;
        }
    }
}

void Widget::set_frame(const Rect& f) {
    frame_ = f;
    layout();
}

void Widget::set_host(Host* h) {
    host_ = h;
    for (auto& c : children_) c->set_host(h);
}

Point Widget::to_root(Point p) const {
    const Widget* w = this;
    while (w) {
        p.x += w->frame_.x;
        p.y += w->frame_.y;
        w = w->parent_;
    }
    return p;
}

Point Widget::from_root(Point p) const {
    const Widget* w = this;
    while (w) {
        p.x -= w->frame_.x;
        p.y -= w->frame_.y;
        w = w->parent_;
    }
    return p;
}

void Widget::draw_tree(DrawContext& ctx, const Rect& clip) {
    if (!visible_) return;
    Rect local_clip = clip.intersect(bounds());
    if (local_clip.w <= 0 || local_clip.h <= 0) return;

    ctx.push_clip(bounds());
    draw(ctx, local_clip);
    for (auto& c : children_) {
        if (!c->visible_) continue;
        Rect cf = c->frame_;
        ctx.push_translate(cf.x, cf.y);
        Rect child_clip = {local_clip.x - cf.x, local_clip.y - cf.y,
                           local_clip.w, local_clip.h};
        c->draw_tree(ctx, child_clip);
        ctx.pop_translate();
    }
    ctx.pop_clip();
}

}  // namespace pancakes::ui
