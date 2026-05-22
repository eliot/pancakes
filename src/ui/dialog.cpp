#include "dialog.h"

namespace pancakes::ui {

namespace {
class ContentHolder : public Widget {
public:
    void draw(DrawContext& ctx, const Rect& clip) override {
        // Transparent — children draw themselves.
    }
};
}  // namespace

Dialog::Dialog(std::string title, float content_w, float content_h)
    : title_(std::move(title)),
      content_w_(content_w),
      content_h_(content_h) {
    auto c = std::make_unique<ContentHolder>();
    content_ = c.get();
    add_child(std::move(c));
}

void Dialog::dismiss() {
    if (on_dismiss_) on_dismiss_();
}

void Dialog::layout() {
    Rect b = bounds();
    float card_w = content_w_;
    float card_h = content_h_ + 80;  // title + padding
    float card_x = (b.w - card_w) / 2;
    float card_y = (b.h - card_h) / 2;
    if (content_) {
        content_->set_frame({card_x + 24, card_y + 50,
                             card_w - 48, content_h_});
    }
}

void Dialog::draw(DrawContext& ctx, const Rect& clip) {
    Rect b = bounds();
    // Backdrop.
    ctx.fill_rect(b, Color::rgba(0, 0, 0, 140));
    float card_w = content_w_;
    float card_h = content_h_ + 80;
    Rect card{(b.w - card_w) / 2, (b.h - card_h) / 2, card_w, card_h};
    ctx.fill_rounded_rect(card, 8, theme().panel);
    ctx.stroke_rounded_rect(card.inset(0.5f, 0.5f), 8, theme().border, 1.0f);

    float ascent = ctx.font_ascent(theme().font_size);
    ctx.draw_text(title_, card.x + 24, card.y + 30,
                  theme().text, theme().font_size + 2, true);
    ctx.fill_rect({card.x + 24, card.y + 44, card.w - 48, 1}, theme().separator);
}

void Dialog::on_mouse_down(const MouseEvent& e) {
    Rect b = bounds();
    float card_w = content_w_;
    float card_h = content_h_ + 80;
    Rect card{(b.w - card_w) / 2, (b.h - card_h) / 2, card_w, card_h};
    if (!card.contains(e.x, e.y)) {
        // Click outside: dismiss. Subclasses may override by overriding this.
        dismiss();
    }
}

void Dialog::on_key_down(const KeyEvent& e) {
    if (e.code == KeyCode::Escape) dismiss();
}

}  // namespace pancakes::ui
