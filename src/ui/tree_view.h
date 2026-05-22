// Hierarchical tree view used for the schema panel. Items are owned by the
// tree and identified by stable integer ids.
#pragma once

#include "widget.h"
#include "scrollbar.h"
#include <functional>
#include <string>
#include <vector>

namespace pancakes::ui {

struct TreeItem {
    int parent = -1;
    std::string label;
    std::string detail;        // grayed-out trailing text (e.g., "TEXT NOT NULL")
    std::string kind;          // arbitrary tag used for icon selection
    bool expanded = false;
    bool has_children = false;
    bool lazy = false;
    int  depth = 0;
    void* user_data = nullptr;
};

class TreeView : public Widget {
public:
    TreeView();

    void clear();
    int  add_root(TreeItem item);
    int  add_item(int parent_id, TreeItem item);
    void set_expanded(int id, bool e);
    void set_has_children(int id, bool v);
    void invalidate_visible();

    // Called when the user clicks a row (single-click).
    void set_on_select(std::function<void(int)> fn) { on_select_ = std::move(fn); }
    // Called when a node is double-clicked OR expanded by arrow.
    void set_on_activate(std::function<void(int)> fn) { on_activate_ = std::move(fn); }
    // Called when a lazy node is being expanded for the first time. The
    // callback should populate children via add_child(id, ...).
    void set_on_expand_lazy(std::function<void(int)> fn) { on_expand_lazy_ = std::move(fn); }

    int selected() const { return selected_; }
    void set_selected(int id);
    const std::vector<TreeItem>& items() const { return items_; }

    void layout() override;
    void draw(DrawContext& ctx, const Rect& clip) override;
    void on_mouse_down(const MouseEvent& e) override;
    void on_mouse_scroll(const MouseEvent& e) override;
    void on_key_down(const KeyEvent& e) override;
    bool wants_focus() const override { return true; }

private:
    void rebuild_visible();
    int  visible_index_at_y(float y) const;
    Rect chevron_rect(int row) const;

    std::vector<TreeItem> items_;
    std::vector<int>      visible_;     // indices into items_

    int selected_ = -1;
    Scrollbar* vscroll_ = nullptr;
    float scroll_y_ = 0;

    std::function<void(int)> on_select_;
    std::function<void(int)> on_activate_;
    std::function<void(int)> on_expand_lazy_;
};

}  // namespace pancakes::ui
