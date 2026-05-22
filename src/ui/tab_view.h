// A simple tabbed container. Each tab owns a Widget; the active tab fills the
// content area, others are hidden.
#pragma once

#include "widget.h"
#include <functional>
#include <string>
#include <vector>

namespace pancakes::ui {

class TabView : public Widget {
public:
    TabView();

    int add_tab(const std::string& label, std::unique_ptr<Widget> w,
                bool closable = true);
    void close_tab(int index);
    void set_active(int index);
    int  active() const { return active_; }
    int  tab_count() const { return (int)tabs_.size(); }
    const std::string& tab_label(int i) const { return tabs_[i].label; }
    Widget* tab_content(int i) const { return tabs_[i].widget; }

    void set_on_close(std::function<void(int)> fn) { on_close_ = std::move(fn); }

    void layout() override;
    void draw(DrawContext& ctx, const Rect& clip) override;
    void on_mouse_down(const MouseEvent& e) override;

private:
    static constexpr float kTabBarHeight = 28;

    struct Tab {
        std::string label;
        Widget* widget = nullptr;
        bool    closable = true;
        float   x = 0;
        float   w = 0;
    };

    std::vector<Tab> tabs_;
    int active_ = -1;
    std::function<void(int)> on_close_;
};

}  // namespace pancakes::ui
