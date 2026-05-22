#include "menu_bar.h"

namespace pancakes::ui {

float MenuBar::height() {
    return theme().titlebar_inset_top + 44.0f;
}

MenuBar::MenuBar() {
    auto dd = std::make_unique<Dropdown>();
    connection_dd_ = dd.get();
    dd->set_options({"No connections"});
    dd->set_on_change([this](int i) {
        if (i < 0 || i >= (int)ids_.size()) return;
        active_id_ = ids_[i];
        if (on_change_conn_) on_change_conn_(active_id_);
    });
    add_child(std::move(dd));

    auto nb = std::make_unique<Button>("+ Connection",
                                       [this]() { if (on_new_) on_new_(); },
                                       ButtonStyle::Secondary);
    new_btn_ = nb.get();
    add_child(std::move(nb));

    auto nt = std::make_unique<Button>("New Query",
                                       [this]() { if (on_new_tab_) on_new_tab_(); },
                                       ButtonStyle::Secondary);
    new_tab_btn_ = nt.get();
    add_child(std::move(nt));

    auto rb = std::make_unique<Button>("▶ Run",
                                       [this]() { if (on_run_) on_run_(); },
                                       ButtonStyle::Primary);
    run_btn_ = rb.get();
    add_child(std::move(rb));
}

void MenuBar::set_connections(const std::vector<std::pair<std::string, std::string>>& names_and_ids) {
    ids_.clear();
    std::vector<std::string> opts;
    if (names_and_ids.empty()) {
        opts.push_back("No connections");
        ids_.push_back("");
    } else {
        for (const auto& [name, id] : names_and_ids) {
            opts.push_back(name);
            ids_.push_back(id);
        }
    }
    connection_dd_->set_options(opts);
    if (!active_id_.empty()) {
        for (size_t i = 0; i < ids_.size(); ++i) {
            if (ids_[i] == active_id_) {
                connection_dd_->set_selected_index((int)i);
                break;
            }
        }
    }
}

void MenuBar::set_active_connection(const std::string& id) {
    active_id_ = id;
    for (size_t i = 0; i < ids_.size(); ++i) {
        if (ids_[i] == id) {
            connection_dd_->set_selected_index((int)i);
            break;
        }
    }
    invalidate();
}

void MenuBar::layout() {
    Rect b = bounds();
    float pad = 8;
    float toolbar_top = theme().titlebar_inset_top;
    float toolbar_h   = b.h - toolbar_top;
    float field_top = toolbar_top + (toolbar_h - theme().input_height) / 2;
    float btn_top   = toolbar_top + (toolbar_h - theme().button_height) / 2;
    float left_inset = std::max(theme().titlebar_inset_left, pad);
    float x = left_inset;

    if (connection_dd_) {
        connection_dd_->set_frame({x, field_top, 220, theme().input_height});
        x += 220 + pad;
    }
    if (new_btn_) {
        new_btn_->set_frame({x, btn_top, 110, theme().button_height});
        x += 110 + pad;
    }
    if (new_tab_btn_) {
        new_tab_btn_->set_frame({x, btn_top, 90, theme().button_height});
        x += 90 + pad;
    }
    if (run_btn_) {
        run_btn_->set_frame({b.w - 90 - pad, btn_top, 90, theme().button_height});
    }
}

void MenuBar::draw(DrawContext& ctx, const Rect& clip) {
    Rect b = bounds();
    ctx.fill_rect(b, theme().panel);
    ctx.fill_rect({0, b.h - 1, b.w, 1}, theme().border);
    // App title centered in the title-bar inset (visible to the right of
    // traffic lights on macOS, full-width elsewhere).
    float ascent = ctx.font_ascent(theme().font_size_small);
    float fh = ctx.font_height(theme().font_size_small);
    float title_h = std::max(theme().titlebar_inset_top, 22.0f);
    float tw = ctx.measure_text("Pancakes", theme().font_size_small, true);
    ctx.draw_text("Pancakes", (b.w - tw) / 2,
                  (title_h - fh) / 2 + ascent,
                  theme().text_dim, theme().font_size_small, /*bold=*/true);
}

}  // namespace pancakes::ui
