// Top toolbar with action buttons and connection picker.
#pragma once

#include "button.h"
#include "dropdown.h"
#include "widget.h"

#include <functional>
#include <string>
#include <vector>

namespace pancakes::ui {

class MenuBar : public Widget {
public:
    // The toolbar always reserves space for native title-bar controls on top
    // (traffic lights on macOS) plus the actual toolbar row below them.
    static float height();

    MenuBar();

    // Connection list shown in the dropdown. The first entry is always
    // "Choose connection…" (selected_index == -1 maps to slot 0).
    void set_connections(const std::vector<std::pair<std::string, std::string>>& names_and_ids);
    void set_active_connection(const std::string& id);
    std::string active_connection_id() const { return active_id_; }

    void set_on_new_connection(std::function<void()> fn) { on_new_ = std::move(fn); }
    void set_on_change_connection(std::function<void(const std::string&)> fn) {
        on_change_conn_ = std::move(fn);
    }
    void set_on_run(std::function<void()> fn) { on_run_ = std::move(fn); }
    void set_on_new_tab(std::function<void()> fn) { on_new_tab_ = std::move(fn); }

    void layout() override;
    void draw(DrawContext& ctx, const Rect& clip) override;

private:
    Dropdown* connection_dd_ = nullptr;
    Button* new_btn_ = nullptr;
    Button* run_btn_ = nullptr;
    Button* new_tab_btn_ = nullptr;

    std::vector<std::string> ids_;   // parallel with dropdown options (excluding header)
    std::string active_id_;

    std::function<void()> on_new_;
    std::function<void(const std::string&)> on_change_conn_;
    std::function<void()> on_run_;
    std::function<void()> on_new_tab_;
};

}  // namespace pancakes::ui
