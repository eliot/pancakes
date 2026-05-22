#include "results_grid.h"

#include <algorithm>
#include <cstdio>

namespace pancakes::ui {

ResultsGrid::ResultsGrid() {
    auto h = std::make_unique<Scrollbar>(ScrollbarOrientation::Horizontal);
    hscroll_ = h.get();
    h->set_on_change([this](float v) { scroll_x_ = v; invalidate(); });
    add_child(std::move(h));

    auto v = std::make_unique<Scrollbar>(ScrollbarOrientation::Vertical);
    vscroll_ = v.get();
    v->set_on_change([this](float v2) { scroll_y_ = v2; invalidate(); });
    add_child(std::move(v));
}

void ResultsGrid::clear() {
    result_ = db::ResultSet{};
    col_widths_.clear();
    sel_row_ = sel_col_ = -1;
    scroll_x_ = scroll_y_ = 0;
    invalidate();
}

void ResultsGrid::set_result(const db::ResultSet& rs) {
    result_ = rs;
    col_widths_.assign(rs.columns.size(), kDefaultColWidth);
    sel_row_ = sel_col_ = -1;
    scroll_x_ = scroll_y_ = 0;
    char buf[256];
    if (!rs.error.empty()) {
        std::snprintf(buf, sizeof(buf), "Error: %s", rs.error.c_str());
        status_ = buf;
    } else if (rs.columns.empty()) {
        std::snprintf(buf, sizeof(buf), "OK • %lld rows affected • %.1f ms",
                      (long long)rs.rows_affected, rs.elapsed_ms);
        status_ = buf;
    } else {
        std::snprintf(buf, sizeof(buf), "%zu rows • %.1f ms",
                      rs.rows.size(), rs.elapsed_ms);
        status_ = buf;
    }
    invalidate();
}

void ResultsGrid::set_status(const std::string& s) {
    status_ = s;
    invalidate();
}

Rect ResultsGrid::data_area() const {
    Rect b = bounds();
    return {0, kHeaderHeight, b.w - theme().scrollbar_size,
            b.h - kHeaderHeight - kStatusHeight - theme().scrollbar_size};
}

void ResultsGrid::layout() {
    Rect b = bounds();
    float sw = theme().scrollbar_size;
    Rect da = data_area();
    if (hscroll_) hscroll_->set_frame({0, b.h - kStatusHeight - sw,
                                       b.w - sw, sw});
    if (vscroll_) vscroll_->set_frame({b.w - sw, kHeaderHeight, sw, da.h});
}

void ResultsGrid::draw(DrawContext& ctx, const Rect& clip) {
    Rect b = bounds();
    ctx.fill_rect(b, theme().panel);

    Rect da = data_area();

    // Compute total content width.
    float total_w = kRowNumWidth;
    for (float w : col_widths_) total_w += w;
    float row_h = theme().row_height;
    float total_h = result_.rows.size() * row_h;

    if (hscroll_) {
        hscroll_->set_range(total_w);
        hscroll_->set_viewport(b.w - theme().scrollbar_size);
    }
    if (vscroll_) {
        vscroll_->set_range(total_h);
        vscroll_->set_viewport(da.h);
    }

    // Header row.
    Rect hdr{0, 0, b.w - theme().scrollbar_size, kHeaderHeight};
    ctx.fill_rect(hdr, theme().panel_alt);
    ctx.fill_rect({0, kHeaderHeight - 1, hdr.w, 1}, theme().border);

    // Row-number column header (sticky).
    Rect rn_hdr{0, 0, kRowNumWidth, kHeaderHeight};
    ctx.fill_rect(rn_hdr, theme().panel_alt);
    ctx.fill_rect({kRowNumWidth - 1, 0, 1, kHeaderHeight}, theme().border);

    float ascent = ctx.font_ascent(theme().font_size_small);
    float fh = ctx.font_height(theme().font_size_small);
    float ascent_b = ctx.font_ascent(theme().font_size, true);
    float fh_b = ctx.font_height(theme().font_size, true);

    // Column headers.
    {
        ctx.push_clip({kRowNumWidth, 0, hdr.w - kRowNumWidth, kHeaderHeight});
        float x = kRowNumWidth - scroll_x_;
        for (size_t c = 0; c < result_.columns.size(); ++c) {
            float w = col_widths_[c];
            Rect cr{x, 0, w, kHeaderHeight};
            ctx.fill_rect({x + w - 1, 0, 1, kHeaderHeight}, theme().border);
            ctx.draw_text(result_.columns[c].name, x + 6,
                          (kHeaderHeight - fh_b) / 2 + ascent_b,
                          theme().text, theme().font_size, true);
            if (!result_.columns[c].type_name.empty()) {
                ctx.draw_text(result_.columns[c].type_name,
                              x + 6 + ctx.measure_text(result_.columns[c].name,
                                                       theme().font_size, true) + 6,
                              (kHeaderHeight - fh_b) / 2 + ascent_b,
                              theme().text_muted, theme().font_size_small);
            }
            x += w;
        }
        ctx.pop_clip();
    }

    // Data area.
    ctx.push_clip(da);

    int first_row = std::max(0, (int)(scroll_y_ / row_h));
    int last_row  = std::min((int)result_.rows.size(),
                             (int)((scroll_y_ + da.h) / row_h) + 1);

    for (int r = first_row; r < last_row; ++r) {
        float y = da.y + r * row_h - scroll_y_;
        Rect rr{0, y, b.w - theme().scrollbar_size, row_h};
        if (r % 2 == 1) ctx.fill_rect(rr, theme().row_alt);
        if (r == sel_row_) {
            ctx.fill_rect(rr, theme().row_selected);
        }

        // Row number cell (sticky).
        Rect rn{0, y, kRowNumWidth, row_h};
        ctx.fill_rect(rn, theme().panel_alt);
        char num[16];
        std::snprintf(num, sizeof(num), "%d", r + 1);
        float nw = ctx.measure_text(num, theme().font_size_small);
        ctx.draw_text(num, kRowNumWidth - 8 - nw,
                      y + (row_h - fh) / 2 + ascent,
                      theme().text_muted, theme().font_size_small);
        ctx.fill_rect({kRowNumWidth - 1, y, 1, row_h}, theme().border);

        // Cells.
        ctx.push_clip({kRowNumWidth, y, b.w - theme().scrollbar_size - kRowNumWidth, row_h});
        float x = kRowNumWidth - scroll_x_;
        for (size_t c = 0; c < result_.columns.size(); ++c) {
            float w = col_widths_[c];
            const auto& cell = result_.rows[r][c];
            Color tc = theme().text;
            std::string txt = cell.is_null ? "NULL" : cell.text;
            if (cell.is_null) tc = theme().text_muted;
            // Truncate with ellipsis if too wide.
            float text_w = ctx.measure_text(txt, theme().font_size_mono, false, true);
            if (text_w > w - 12) {
                while (!txt.empty() && ctx.measure_text(txt + "…",
                                                        theme().font_size_mono,
                                                        false, true) > w - 12) {
                    txt.pop_back();
                }
                txt += "…";
            }
            ctx.draw_text(txt, x + 6,
                          y + (row_h - fh_b) / 2 + ascent_b,
                          tc, theme().font_size_mono, false, true);
            ctx.fill_rect({x + w - 1, y, 1, row_h}, theme().separator);
            x += w;
        }
        ctx.pop_clip();
    }

    ctx.pop_clip();

    // Status bar.
    Rect sb{0, b.h - kStatusHeight, b.w, kStatusHeight};
    ctx.fill_rect(sb, theme().panel_alt);
    ctx.fill_rect({0, sb.y, sb.w, 1}, theme().border);
    ctx.draw_text(status_, 8,
                  sb.y + (kStatusHeight - fh) / 2 + ascent,
                  theme().text_dim, theme().font_size_small);
}

int ResultsGrid::col_at_x(float x) const {
    float xx = x + scroll_x_ - kRowNumWidth;
    float a = 0;
    for (size_t i = 0; i < col_widths_.size(); ++i) {
        a += col_widths_[i];
        if (xx <= a) return (int)i;
    }
    return -1;
}

int ResultsGrid::row_at_y(float y) const {
    Rect da = data_area();
    if (y < da.y || y > da.y + da.h) return -1;
    int r = (int)((y - da.y + scroll_y_) / theme().row_height);
    if (r < 0 || r >= (int)result_.rows.size()) return -1;
    return r;
}

int ResultsGrid::divider_under_x(float x) const {
    float xx = x + scroll_x_;
    float a = kRowNumWidth;
    for (size_t i = 0; i < col_widths_.size(); ++i) {
        a += col_widths_[i];
        if (std::abs(xx - a) <= 4) return (int)i;
    }
    return -1;
}

void ResultsGrid::on_mouse_down(const MouseEvent& e) {
    request_focus();
    if (e.y < kHeaderHeight) {
        int d = divider_under_x(e.x);
        if (d >= 0) {
            resizing_col_ = d;
            resize_start_w_ = col_widths_[d];
            resize_start_x_ = e.x;
            if (host()) host()->capture_mouse(this);
            return;
        }
    }
    int r = row_at_y(e.y);
    int c = col_at_x(e.x);
    if (r >= 0) {
        sel_row_ = r;
        sel_col_ = c;
        invalidate();
    }
}

void ResultsGrid::on_mouse_drag(const MouseEvent& e) {
    if (resizing_col_ >= 0) {
        float w = resize_start_w_ + (e.x - resize_start_x_);
        if (w < kMinColWidth) w = kMinColWidth;
        col_widths_[resizing_col_] = w;
        invalidate();
    }
}

void ResultsGrid::on_mouse_up(const MouseEvent& e) {
    if (resizing_col_ >= 0) {
        resizing_col_ = -1;
        if (host()) host()->release_mouse(this);
    }
}

void ResultsGrid::on_mouse_move(const MouseEvent& e) {
    CursorType c = CursorType::Default;
    if (e.y < kHeaderHeight && divider_under_x(e.x) >= 0) {
        c = CursorType::ResizeHorizontal;
    }
    if (host()) host()->set_cursor(c);
}

void ResultsGrid::on_mouse_scroll(const MouseEvent& e) {
    vscroll_->set_value(scroll_y_ - e.scroll_y * theme().row_height * 3);
    if (e.scroll_x != 0)
        hscroll_->set_value(scroll_x_ - e.scroll_x * 30);
}

void ResultsGrid::on_key_down(const KeyEvent& e) {
    if (e.mods.primary() && e.code == KeyCode::C) {
        if (sel_row_ >= 0 && sel_col_ >= 0 &&
            sel_row_ < (int)result_.rows.size() &&
            sel_col_ < (int)result_.rows[sel_row_].size()) {
            const auto& cell = result_.rows[sel_row_][sel_col_];
            if (host() && host()->window())
                host()->window()->set_clipboard_text(cell.is_null ? "" : cell.text);
        }
        return;
    }
    int r = sel_row_, c = sel_col_;
    switch (e.code) {
        case KeyCode::Up:    if (r > 0) r--; break;
        case KeyCode::Down:  if (r + 1 < (int)result_.rows.size()) r++; break;
        case KeyCode::Left:  if (c > 0) c--; break;
        case KeyCode::Right: if (c + 1 < (int)result_.columns.size()) c++; break;
        case KeyCode::Home:  c = 0; break;
        case KeyCode::End:   c = (int)result_.columns.size() - 1; break;
        case KeyCode::PageUp: {
            float page_rows = data_area().h / theme().row_height;
            r = std::max(0, r - (int)page_rows);
            break;
        }
        case KeyCode::PageDown: {
            float page_rows = data_area().h / theme().row_height;
            r = std::min((int)result_.rows.size() - 1, r + (int)page_rows);
            break;
        }
        default: return;
    }
    sel_row_ = r;
    sel_col_ = c;
    invalidate();
}

}  // namespace pancakes::ui
