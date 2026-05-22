#include "tree_view.h"

#include <algorithm>

namespace pancakes::ui {

TreeView::TreeView() {
    auto sb = std::make_unique<Scrollbar>(ScrollbarOrientation::Vertical);
    vscroll_ = sb.get();
    sb->set_on_change([this](float v) {
        scroll_y_ = v;
        invalidate();
    });
    add_child(std::move(sb));
}

void TreeView::clear() {
    items_.clear();
    visible_.clear();
    selected_ = -1;
    scroll_y_ = 0;
    invalidate();
}

int TreeView::add_root(TreeItem item) {
    item.parent = -1;
    item.depth = 0;
    int id = (int)items_.size();
    items_.push_back(std::move(item));
    invalidate_visible();
    return id;
}

int TreeView::add_item(int parent_id, TreeItem item) {
    if (parent_id < 0 || parent_id >= (int)items_.size()) return -1;
    item.parent = parent_id;
    item.depth = items_[parent_id].depth + 1;
    items_[parent_id].has_children = true;
    int id = (int)items_.size();
    items_.push_back(std::move(item));
    invalidate_visible();
    return id;
}

void TreeView::set_expanded(int id, bool e) {
    if (id < 0 || id >= (int)items_.size()) return;
    if (items_[id].expanded == e) return;
    items_[id].expanded = e;
    if (e && items_[id].lazy) {
        items_[id].lazy = false;
        if (on_expand_lazy_) on_expand_lazy_(id);
    }
    invalidate_visible();
}

void TreeView::set_has_children(int id, bool v) {
    if (id < 0 || id >= (int)items_.size()) return;
    items_[id].has_children = v;
    invalidate_visible();
}

void TreeView::invalidate_visible() {
    rebuild_visible();
    invalidate();
}

void TreeView::set_selected(int id) {
    selected_ = id;
    invalidate();
}

void TreeView::rebuild_visible() {
    visible_.clear();
    std::vector<bool> expanded_open(items_.size(), true);
    for (size_t i = 0; i < items_.size(); ++i) {
        const TreeItem& it = items_[i];
        bool ancestor_open = it.parent < 0 ? true : expanded_open[it.parent];
        if (ancestor_open) visible_.push_back((int)i);
        expanded_open[i] = ancestor_open && it.expanded;
    }
}

void TreeView::layout() {
    Rect b = bounds();
    if (vscroll_) {
        float sw = theme().scrollbar_size;
        vscroll_->set_frame({b.w - sw, 0, sw, b.h});
    }
    rebuild_visible();
    float total = visible_.size() * theme().row_height;
    if (vscroll_) {
        vscroll_->set_range(total);
        vscroll_->set_viewport(b.h);
    }
}

Rect TreeView::chevron_rect(int row) const {
    float row_h = theme().row_height;
    float y = row * row_h - scroll_y_;
    int idx = visible_[row];
    const TreeItem& it = items_[idx];
    float x = 4 + it.depth * 14;
    return {x, y + (row_h - 12) / 2, 12, 12};
}

int TreeView::visible_index_at_y(float y) const {
    float row_h = theme().row_height;
    int row = (int)((y + scroll_y_) / row_h);
    if (row < 0 || row >= (int)visible_.size()) return -1;
    return row;
}

void TreeView::draw(DrawContext& ctx, const Rect& clip) {
    Rect b = bounds();
    ctx.fill_rect(b, theme().panel);

    float row_h = theme().row_height;
    int first = std::max(0, (int)(scroll_y_ / row_h));
    int last = std::min((int)visible_.size(),
                        (int)((scroll_y_ + b.h) / row_h) + 1);

    for (int row = first; row < last; ++row) {
        int idx = visible_[row];
        const TreeItem& it = items_[idx];
        float y = row * row_h - scroll_y_;
        Rect rr{0, y, b.w - theme().scrollbar_size, row_h};

        if (idx == selected_) {
            ctx.fill_rect(rr, theme().row_selected);
        }

        float x = 4 + it.depth * 14;

        // Chevron for expandable rows.
        if (it.has_children) {
            Rect cr = chevron_rect(row);
            // Draw a small triangle.
            Color cc = theme().text_dim;
            float cx = cr.x + cr.w / 2;
            float cy = cr.y + cr.h / 2;
            if (it.expanded) {
                ctx.draw_line(cx - 4, cy - 2, cx + 4, cy - 2, cc, 1.5f);
                ctx.draw_line(cx - 4, cy - 2, cx,     cy + 4, cc, 1.5f);
                ctx.draw_line(cx + 4, cy - 2, cx,     cy + 4, cc, 1.5f);
            } else {
                ctx.draw_line(cx - 2, cy - 4, cx - 2, cy + 4, cc, 1.5f);
                ctx.draw_line(cx - 2, cy - 4, cx + 4, cy,     cc, 1.5f);
                ctx.draw_line(cx - 2, cy + 4, cx + 4, cy,     cc, 1.5f);
            }
        }
        x += 16;

        // Kind icon (a colored pill).
        Color icon_c = theme().text_muted;
        if (it.kind == "table") icon_c = Color::hex(0x4caf50);
        else if (it.kind == "view") icon_c = Color::hex(0x4c8df6);
        else if (it.kind == "index") icon_c = Color::hex(0xffa726);
        else if (it.kind == "column") icon_c = Color::hex(0x9aa0a6);
        else if (it.kind == "database") icon_c = Color::hex(0xab47bc);
        else if (it.kind == "folder") icon_c = Color::hex(0x6f757c);
        ctx.fill_rounded_rect({x, y + (row_h - 10) / 2, 10, 10}, 2.0f, icon_c);
        x += 16;

        float ascent = ctx.font_ascent(theme().font_size);
        float fh = ctx.font_height(theme().font_size);
        float ty = y + (row_h - fh) / 2 + ascent;
        ctx.draw_text(it.label, x, ty, theme().text, theme().font_size);
        if (!it.detail.empty()) {
            float lw = ctx.measure_text(it.label, theme().font_size);
            ctx.draw_text(it.detail, x + lw + 8, ty, theme().text_muted,
                          theme().font_size_small);
        }
    }

    // Border on the right.
    ctx.fill_rect({b.w - 1, 0, 1, b.h}, theme().border);
}

void TreeView::on_mouse_down(const MouseEvent& e) {
    request_focus();
    int row = visible_index_at_y(e.y);
    if (row < 0) return;
    int idx = visible_[row];
    selected_ = idx;
    Rect cr = chevron_rect(row);
    bool on_chevron = cr.contains(e.x, e.y);
    if (on_chevron && items_[idx].has_children) {
        set_expanded(idx, !items_[idx].expanded);
    } else if (e.click_count >= 2 && items_[idx].has_children) {
        set_expanded(idx, !items_[idx].expanded);
        if (on_activate_) on_activate_(idx);
    } else if (e.click_count >= 2) {
        if (on_activate_) on_activate_(idx);
    }
    if (on_select_) on_select_(idx);
    invalidate();
}

void TreeView::on_mouse_scroll(const MouseEvent& e) {
    if (!vscroll_) return;
    vscroll_->set_value(scroll_y_ - e.scroll_y * theme().row_height * 3);
}

void TreeView::on_key_down(const KeyEvent& e) {
    if (visible_.empty()) return;
    int sel_row = -1;
    for (size_t i = 0; i < visible_.size(); ++i) {
        if (visible_[i] == selected_) { sel_row = (int)i; break; }
    }
    auto move = [&](int delta) {
        int n = (int)visible_.size();
        int r = std::clamp((sel_row < 0 ? 0 : sel_row + delta), 0, n - 1);
        selected_ = visible_[r];
        if (on_select_) on_select_(selected_);
        // Keep visible.
        Rect b = bounds();
        float y = r * theme().row_height;
        if (y < scroll_y_) vscroll_->set_value(y);
        else if (y + theme().row_height > scroll_y_ + b.h)
            vscroll_->set_value(y + theme().row_height - b.h);
        invalidate();
    };
    switch (e.code) {
        case KeyCode::Up:    move(-1); break;
        case KeyCode::Down:  move(1);  break;
        case KeyCode::Left:
            if (selected_ >= 0 && items_[selected_].expanded)
                set_expanded(selected_, false);
            else if (selected_ >= 0 && items_[selected_].parent >= 0) {
                selected_ = items_[selected_].parent;
                if (on_select_) on_select_(selected_);
                invalidate();
            }
            break;
        case KeyCode::Right:
            if (selected_ >= 0 && items_[selected_].has_children &&
                !items_[selected_].expanded) {
                set_expanded(selected_, true);
            }
            break;
        case KeyCode::Return:
            if (selected_ >= 0 && on_activate_) on_activate_(selected_);
            break;
        default: break;
    }
}

}  // namespace pancakes::ui
