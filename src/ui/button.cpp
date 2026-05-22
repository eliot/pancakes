#include "button.h"

namespace pancakes::ui {

Button::Button(std::string label, std::function<void()> on_click,
               ButtonStyle style)
    : label_(std::move(label)),
      on_click_(std::move(on_click)),
      style_(style) {}

void Button::set_label(std::string s) {
    label_ = std::move(s);
    invalidate();
}

void Button::set_enabled(bool e) {
    if (enabled_ == e) return;
    enabled_ = e;
    invalidate();
}

void Button::draw(DrawContext& ctx, const Rect& clip) {
    Rect b = bounds();
    Color bg, fg, border;
    if (style_ == ButtonStyle::Primary) {
        bg = pressed_ ? theme().accent_pressed
                      : (hovered_ ? theme().accent_hover : theme().accent);
        fg = Color::hex(0xffffff);
        border = bg;
    } else if (style_ == ButtonStyle::Toolbar) {
        if (pressed_)      bg = theme().panel_alt;
        else if (hovered_) bg = theme().row_hover;
        else               bg = {0, 0, 0, 0};
        fg = theme().text;
        border = {0, 0, 0, 0};
    } else {
        bg = pressed_ ? theme().panel_alt
                      : (hovered_ ? theme().row_hover : theme().panel);
        fg = theme().text;
        border = theme().border;
    }
    if (!enabled_) {
        bg.a = 128;
        fg = theme().text_muted;
    }

    if (style_ != ButtonStyle::Toolbar) {
        ctx.fill_rounded_rect(b, 4.0f, bg);
        if (border.a > 0)
            ctx.stroke_rounded_rect(b.inset(0.5f, 0.5f), 4.0f, border, 1.0f);
    } else {
        if (bg.a > 0) ctx.fill_rounded_rect(b, 3.0f, bg);
    }

    float text_w = ctx.measure_text(label_, theme().font_size);
    float ascent = ctx.font_ascent(theme().font_size);
    float total_h = ctx.font_height(theme().font_size);
    ctx.draw_text(label_, b.x + (b.w - text_w) / 2,
                  b.y + (b.h - total_h) / 2 + ascent,
                  fg, theme().font_size);
}

void Button::on_mouse_down(const MouseEvent& e) {
    if (!enabled_) return;
    pressed_ = true;
    if (host()) host()->capture_mouse(this);
    invalidate();
}

void Button::on_mouse_up(const MouseEvent& e) {
    if (!enabled_) return;
    bool was_pressed = pressed_;
    pressed_ = false;
    if (host()) host()->release_mouse(this);
    invalidate();
    if (was_pressed && hit_test({e.x, e.y}) && on_click_) on_click_();
}

void Button::on_mouse_enter() {
    hovered_ = true;
    invalidate();
}

void Button::on_mouse_leave() {
    hovered_ = false;
    pressed_ = false;
    invalidate();
}

}  // namespace pancakes::ui
