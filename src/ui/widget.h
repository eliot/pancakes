// Widget base. Every UI element extends Widget. The MainWindow holds a
// root widget and forwards platform events to it through hit-testing.
#pragma once

#include "../platform/platform.h"
#include "theme.h"

#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace pancakes::ui {

class Widget {
public:
    Widget() = default;
    virtual ~Widget() = default;

    Widget(const Widget&) = delete;
    Widget& operator=(const Widget&) = delete;

    // Hierarchy.
    void add_child(std::unique_ptr<Widget> child);
    void remove_child(Widget* child);
    void clear_children() { children_.clear(); }
    Widget* parent() const { return parent_; }
    const std::vector<std::unique_ptr<Widget>>& children() const { return children_; }

    // Geometry. `frame` is in parent-local coordinates.
    Rect frame() const { return frame_; }
    virtual void set_frame(const Rect& f);
    Rect bounds() const { return {0, 0, frame_.w, frame_.h}; }

    // Convert a point from this widget's coordinate space to a child's, or to
    // root.
    Point to_root(Point p) const;
    Point from_root(Point p) const;

    // Painting & layout.
    virtual void layout() {}
    void draw_tree(DrawContext& ctx, const Rect& clip);
    virtual void draw(DrawContext& ctx, const Rect& clip) {}

    // Event delivery. Default behavior dispatches to children based on
    // hit-testing.
    virtual bool wants_focus() const { return false; }
    virtual void on_focus_changed(bool focused) { focused_ = focused; }
    bool focused() const { return focused_; }

    virtual void on_mouse_down(const MouseEvent& e) {}
    virtual void on_mouse_up(const MouseEvent& e) {}
    virtual void on_mouse_move(const MouseEvent& e) {}
    virtual void on_mouse_drag(const MouseEvent& e) {}
    virtual void on_mouse_scroll(const MouseEvent& e) {}
    virtual void on_mouse_enter() {}
    virtual void on_mouse_leave() {}
    virtual void on_key_down(const KeyEvent& e) {}
    virtual void on_text_input(const std::string& utf8) {}
    virtual CursorType cursor_at(Point) const { return CursorType::Default; }

    // True if this widget should swallow a mouse event landing inside it
    // rather than passing it to children-then-self. Most widgets only react
    // when the user clicks them, so this returns true by default.
    virtual bool absorbs_mouse() const { return true; }

    // Test if local point is inside this widget. Override for non-rect shapes.
    virtual bool hit_test(Point local) const {
        return local.x >= 0 && local.y >= 0 &&
               local.x < frame_.w && local.y < frame_.h;
    }

    bool visible() const { return visible_; }
    void set_visible(bool v) { visible_ = v; }

    // Owner hookup so widgets can request repaints.
    class Host {
    public:
        virtual ~Host() = default;
        virtual void invalidate(Widget* w) = 0;
        virtual void set_focus(Widget* w) = 0;
        virtual Widget* focus() const = 0;
        virtual void set_cursor(CursorType c) = 0;
        virtual Window* window() = 0;
        virtual void capture_mouse(Widget* w) = 0;
        virtual void release_mouse(Widget* w) = 0;
    };

    void set_host(Host* h);
    Host* host() const { return host_; }
    void invalidate() { if (host_) host_->invalidate(this); }
    void request_focus() { if (host_) host_->set_focus(this); }

private:
    friend class WidgetTree;

    Widget* parent_ = nullptr;
    Host*   host_   = nullptr;
    Rect    frame_  = {0, 0, 0, 0};
    bool    visible_ = true;
    bool    focused_ = false;
    std::vector<std::unique_ptr<Widget>> children_;
};

}  // namespace pancakes::ui
