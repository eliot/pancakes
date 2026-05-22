#include "tab_view.h"

namespace pancakes::ui {

TabView::TabView() {}

int TabView::add_tab(const std::string& label, std::unique_ptr<Widget> w,
                     bool closable) {
    Tab t;
    t.label = label;
    t.widget = w.get();
    t.closable = closable;
    add_child(std::move(w));
    tabs_.push_back(t);
    if (active_ < 0) active_ = 0;
    layout();
    invalidate();
    return (int)tabs_.size() - 1;
}

void TabView::close_tab(int index) {
    if (index < 0 || index >= (int)tabs_.size()) return;
    Widget* w = tabs_[index].widget;
    tabs_.erase(tabs_.begin() + index);
    remove_child(w);
    if (tabs_.empty()) active_ = -1;
    else if (active_ >= (int)tabs_.size()) active_ = (int)tabs_.size() - 1;
    if (on_close_) on_close_(index);
    layout();
    invalidate();
}

void TabView::set_active(int index) {
    if (index == active_) return;
    active_ = index;
    layout();
    invalidate();
}

void TabView::layout() {
    Rect b = bounds();
    Rect content{0, kTabBarHeight, b.w, b.h - kTabBarHeight};
    for (size_t i = 0; i < tabs_.size(); ++i) {
        Widget* w = tabs_[i].widget;
        if (!w) continue;
        if ((int)i == active_) {
            w->set_visible(true);
            w->set_frame(content);
        } else {
            w->set_visible(false);
            w->set_frame({0, 0, 0, 0});
        }
    }
}

void TabView::draw(DrawContext& ctx, const Rect& clip) {
    Rect b = bounds();
    ctx.fill_rect({0, 0, b.w, kTabBarHeight}, theme().panel_alt);
    ctx.fill_rect({0, kTabBarHeight - 1, b.w, 1}, theme().border);

    float ascent = ctx.font_ascent(theme().font_size);
    float fh = ctx.font_height(theme().font_size);

    float x = 6;
    for (size_t i = 0; i < tabs_.size(); ++i) {
        Tab& t = tabs_[i];
        float lw = ctx.measure_text(t.label, theme().font_size);
        float tab_w = lw + (t.closable ? 36 : 20);
        Rect tab{x, 4, tab_w, kTabBarHeight - 4};
        bool active = (int)i == active_;
        if (active) {
            ctx.fill_rounded_rect({tab.x, tab.y, tab.w, tab.h + 2}, 4,
                                  theme().panel);
            ctx.fill_rect({tab.x, tab.y + tab.h, tab.w, 2}, theme().panel);
        }
        ctx.draw_text(t.label, tab.x + 10,
                      tab.y + (tab.h - fh) / 2 + ascent,
                      active ? theme().text : theme().text_dim,
                      theme().font_size);
        if (t.closable) {
            float cx = tab.x + tab.w - 14;
            float cy = tab.y + tab.h / 2;
            ctx.draw_line(cx - 4, cy - 4, cx + 4, cy + 4,
                          theme().text_muted, 1.2f);
            ctx.draw_line(cx - 4, cy + 4, cx + 4, cy - 4,
                          theme().text_muted, 1.2f);
        }
        t.x = tab.x;
        t.w = tab.w;
        x += tab_w + 2;
    }
}

void TabView::on_mouse_down(const MouseEvent& e) {
    if (e.y > kTabBarHeight) return;
    for (size_t i = 0; i < tabs_.size(); ++i) {
        Tab& t = tabs_[i];
        Rect tab{t.x, 4, t.w, kTabBarHeight - 4};
        if (!tab.contains(e.x, e.y)) continue;
        if (t.closable && e.x >= tab.x + tab.w - 22 && e.x <= tab.x + tab.w - 6) {
            close_tab((int)i);
            return;
        }
        set_active((int)i);
        return;
    }
}

}  // namespace pancakes::ui
