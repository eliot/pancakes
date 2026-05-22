// Tabular data display for query results. Supports horizontal/vertical scroll,
// resizable columns, alternating-row backgrounds, and copy-cell on Cmd/Ctrl+C.
#pragma once

#include "../db/database.h"
#include "scrollbar.h"
#include "widget.h"

#include <string>
#include <vector>

namespace pancakes::ui {

class ResultsGrid : public Widget {
public:
    ResultsGrid();

    void set_result(const db::ResultSet& rs);
    void set_status(const std::string& s);
    void clear();

    void layout() override;
    void draw(DrawContext& ctx, const Rect& clip) override;
    void on_mouse_down(const MouseEvent& e) override;
    void on_mouse_drag(const MouseEvent& e) override;
    void on_mouse_up(const MouseEvent& e) override;
    void on_mouse_move(const MouseEvent& e) override;
    void on_mouse_scroll(const MouseEvent& e) override;
    void on_key_down(const KeyEvent& e) override;
    bool wants_focus() const override { return true; }

private:
    static constexpr float kHeaderHeight = 24;
    static constexpr float kStatusHeight = 22;
    static constexpr float kRowNumWidth  = 50;
    static constexpr float kMinColWidth  = 40;
    static constexpr float kDefaultColWidth = 140;

    Rect data_area() const;
    int  col_at_x(float x) const;
    int  row_at_y(float y) const;
    int  divider_under_x(float x) const;

    db::ResultSet result_;
    std::string   status_;
    std::vector<float> col_widths_;

    Scrollbar* hscroll_ = nullptr;
    Scrollbar* vscroll_ = nullptr;
    float scroll_x_ = 0;
    float scroll_y_ = 0;

    int sel_row_ = -1;
    int sel_col_ = -1;

    int  resizing_col_ = -1;
    float resize_start_w_ = 0;
    float resize_start_x_ = 0;
};

}  // namespace pancakes::ui
