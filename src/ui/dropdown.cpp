#include "dropdown.h"

namespace pancakes::ui {

Dropdown::Dropdown() {}

void Dropdown::set_options(std::vector<std::string> opts) {
    opts_ = std::move(opts);
    if (selected_ >= (int)opts_.size()) selected_ = (int)opts_.size() - 1;
    if (selected_ < 0 && !opts_.empty()) selected_ = 0;
    invalidate();
}

void Dropdown::set_selected_index(int i) {
    selected_ = i;
    invalidate();
}

const std::string& Dropdown::selected_text() const {
    static std::string empty;
    if (selected_ < 0 || selected_ >= (int)opts_.size()) return empty;
    return opts_[selected_];
}

void Dropdown::draw(DrawContext& ctx, const Rect& clip) {
    Rect b = bounds();
    Rect btn{0, 0, b.w, theme().input_height};
    Color border = focused() || open_ ? theme().accent : theme().border;
    ctx.fill_rounded_rect(btn, 4, theme().input_bg);
    ctx.stroke_rounded_rect(btn.inset(0.5f, 0.5f), 4, border, 1.0f);

    float ascent = ctx.font_ascent(theme().font_size);
    float fh = ctx.font_height(theme().font_size);
    ctx.draw_text(selected_text(), 8, (btn.h - fh) / 2 + ascent,
                  theme().text, theme().font_size);

    // Down chevron.
    float cx = btn.w - 14, cy = btn.h / 2;
    ctx.draw_line(cx - 4, cy - 2, cx,     cy + 2, theme().text_dim, 1.5f);
    ctx.draw_line(cx,     cy + 2, cx + 4, cy - 2, theme().text_dim, 1.5f);

    if (open_) {
        Rect pop{0, btn.h, b.w, opts_.size() * 24.0f + 4};
        ctx.fill_rounded_rect(pop, 4, theme().panel);
        ctx.stroke_rounded_rect(pop.inset(0.5f, 0.5f), 4, theme().border, 1.0f);
        for (size_t i = 0; i < opts_.size(); ++i) {
            Rect r{2, btn.h + 2 + (float)i * 24, pop.w - 4, 24};
            if ((int)i == hover_) ctx.fill_rect(r, theme().row_hover);
            if ((int)i == selected_) {
                ctx.fill_rect({r.x + 4, r.y + r.h / 2 - 1, 4, 4}, theme().accent);
            }
            ctx.draw_text(opts_[i], r.x + 16,
                          r.y + (r.h - fh) / 2 + ascent,
                          theme().text, theme().font_size);
        }
    }
}

void Dropdown::on_mouse_down(const MouseEvent& e) {
    request_focus();
    Rect btn{0, 0, frame().w, theme().input_height};
    if (btn.contains(e.x, e.y)) {
        open_ = !open_;
        invalidate();
        return;
    }
    if (open_) {
        int i = (int)((e.y - btn.h - 2) / 24);
        if (i >= 0 && i < (int)opts_.size()) {
            selected_ = i;
            if (on_change_) on_change_(i);
        }
        open_ = false;
        invalidate();
    }
}

void Dropdown::on_mouse_move(const MouseEvent& e) {
    if (!open_) return;
    Rect btn{0, 0, frame().w, theme().input_height};
    int i = (int)((e.y - btn.h - 2) / 24);
    if (i < 0 || i >= (int)opts_.size()) i = -1;
    if (i != hover_) {
        hover_ = i;
        invalidate();
    }
}

void Dropdown::on_mouse_leave() {
    if (hover_ >= 0) {
        hover_ = -1;
        invalidate();
    }
}

void Dropdown::on_key_down(const KeyEvent& e) {
    switch (e.code) {
        case KeyCode::Up:
            if (selected_ > 0) {
                selected_--;
                if (on_change_) on_change_(selected_);
                invalidate();
            }
            break;
        case KeyCode::Down:
            if (selected_ + 1 < (int)opts_.size()) {
                selected_++;
                if (on_change_) on_change_(selected_);
                invalidate();
            }
            break;
        case KeyCode::Return:
        case KeyCode::Space:
            open_ = !open_;
            invalidate();
            break;
        case KeyCode::Escape:
            if (open_) { open_ = false; invalidate(); }
            break;
        default: break;
    }
}

}  // namespace pancakes::ui
