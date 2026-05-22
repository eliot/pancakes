#include "connection_dialog.h"

#include "../platform/platform.h"

#include <cstdio>
#include <cstdlib>

namespace pancakes::ui {

namespace {
struct LabeledRow {
    const char* label;
    Widget*     field;
};
}  // namespace

ConnectionDialog::ConnectionDialog(const db::ConnectionProfile& initial,
                                   SaveCallback on_save,
                                   std::function<void()> on_cancel)
    : Dialog("Connect to a database", 480, 380),
      profile_(initial),
      on_save_(std::move(on_save)),
      on_cancel_(std::move(on_cancel)) {

    set_on_dismiss([this]() { if (on_cancel_) on_cancel_(); });

    auto driver_dd = std::make_unique<Dropdown>();
    driver_dd_ = driver_dd.get();
    std::vector<std::string> drivers;
    for (auto* d : db::all_drivers()) drivers.push_back(d->display_name());
    if (drivers.empty()) drivers.push_back("(no drivers)");
    driver_dd->set_options(drivers);
    int idx = 0;
    auto all = db::all_drivers();
    for (size_t i = 0; i < all.size(); ++i) {
        if (all[i]->kind() == profile_.driver) idx = (int)i;
    }
    driver_dd->set_selected_index(idx);
    driver_dd->set_on_change([this](int i) {
        auto all = db::all_drivers();
        if (i >= 0 && i < (int)all.size()) {
            profile_.driver = all[i]->kind();
        }
        rebuild_fields();
        invalidate();
    });
    content_->add_child(std::move(driver_dd));

    auto add_input = [this](const std::string& placeholder, const std::string& value,
                            bool password = false) -> TextInput* {
        auto in = std::make_unique<TextInput>();
        in->set_placeholder(placeholder);
        in->set_text(value);
        in->set_password(password);
        TextInput* raw = in.get();
        content_->add_child(std::move(in));
        return raw;
    };

    name_in_ = add_input("Connection name", profile_.name);
    host_in_ = add_input("Host", profile_.host.empty() ? "localhost" : profile_.host);
    port_in_ = add_input("Port", profile_.port > 0 ? std::to_string(profile_.port) : "");
    db_in_   = add_input("Database / file path", profile_.database);
    user_in_ = add_input("User", profile_.user);
    pass_in_ = add_input("Password", profile_.password, true);

    auto fb = std::make_unique<Button>("Browse…", [this]() {
        std::string path = platform().open_file_dialog(
            "Open database file", {"db", "sqlite", "sqlite3"});
        if (!path.empty()) db_in_->set_text(path);
    });
    file_btn_ = fb.get();
    content_->add_child(std::move(fb));

    auto tb = std::make_unique<Button>("Test", [this]() {
        if (on_save_) on_save_(collect(), /*test_only=*/true);
    });
    test_btn_ = tb.get();
    content_->add_child(std::move(tb));

    auto cb = std::make_unique<Button>("Cancel", [this]() {
        if (on_cancel_) on_cancel_();
    });
    cancel_btn_ = cb.get();
    content_->add_child(std::move(cb));

    auto sb = std::make_unique<Button>("Save & Connect", [this]() {
        if (on_save_) on_save_(collect(), /*test_only=*/false);
    }, ButtonStyle::Primary);
    save_btn_ = sb.get();
    content_->add_child(std::move(sb));

    rebuild_fields();
}

void ConnectionDialog::rebuild_fields() {
    bool sqlite = profile_.driver == db::DriverKind::SQLite;
    host_in_->set_visible(!sqlite);
    port_in_->set_visible(!sqlite);
    user_in_->set_visible(!sqlite);
    pass_in_->set_visible(!sqlite);
    file_btn_->set_visible(sqlite);
}

db::ConnectionProfile ConnectionDialog::collect() const {
    db::ConnectionProfile p = profile_;
    p.name = name_in_->text();
    p.host = host_in_->text();
    p.port = std::atoi(port_in_->text().c_str());
    p.database = db_in_->text();
    p.user = user_in_->text();
    p.password = pass_in_->text();
    if (p.name.empty()) {
        p.name = p.driver == db::DriverKind::SQLite
                     ? (p.database.empty() ? "SQLite" : p.database)
                     : (p.host + (p.database.empty() ? "" : "/" + p.database));
    }
    return p;
}

void ConnectionDialog::layout() {
    Dialog::layout();
    if (!content_) return;
    Rect c = content_->bounds();
    float row_h = theme().input_height;
    float gap = 12;
    float lab_w = 90;
    float field_w = c.w - lab_w - 12;
    float y = 0;

    driver_dd_->set_frame({lab_w, y, field_w, row_h});
    y += row_h + gap;
    name_in_->set_frame({lab_w, y, field_w, row_h});
    y += row_h + gap;

    if (host_in_->visible()) {
        host_in_->set_frame({lab_w, y, field_w - 90, row_h});
        port_in_->set_frame({lab_w + field_w - 80, y, 80, row_h});
        y += row_h + gap;
    }

    bool sqlite = profile_.driver == db::DriverKind::SQLite;
    if (sqlite) {
        db_in_->set_frame({lab_w, y, field_w - 90, row_h});
        file_btn_->set_frame({lab_w + field_w - 80, y, 80, theme().button_height});
        y += row_h + gap;
    } else {
        db_in_->set_frame({lab_w, y, field_w, row_h});
        y += row_h + gap;
    }

    if (user_in_->visible()) {
        user_in_->set_frame({lab_w, y, field_w, row_h});
        y += row_h + gap;
    }
    if (pass_in_->visible()) {
        pass_in_->set_frame({lab_w, y, field_w, row_h});
        y += row_h + gap;
    }

    // Buttons at bottom.
    float by = c.h - theme().button_height;
    cancel_btn_->set_frame({c.w - 290, by, 90, theme().button_height});
    test_btn_->set_frame({c.w - 195, by, 90, theme().button_height});
    save_btn_->set_frame({c.w - 100, by, 130, theme().button_height});
}

void ConnectionDialog::set_status(const std::string& msg, bool error) {
    status_ = msg;
    status_error_ = error;
    invalidate();
}

void ConnectionDialog::draw(DrawContext& ctx, const Rect& clip) {
    Dialog::draw(ctx, clip);

    // Field labels — drawn in dialog space, at the same y as each input.
    Rect b = bounds();
    float card_w = 480;
    float card_h = 380 + 80;
    float card_x = (b.w - card_w) / 2;
    float card_y = (b.h - card_h) / 2;
    float content_x = card_x + 24;
    float content_y = card_y + 50;
    float ascent = ctx.font_ascent(theme().font_size);
    float fh = ctx.font_height(theme().font_size);

    auto label = [&](const char* s, float y) {
        ctx.draw_text(s, content_x,
                      content_y + y + (theme().input_height - fh) / 2 + ascent,
                      theme().text_dim, theme().font_size);
    };

    float row_h = theme().input_height;
    float gap = 12;
    float y = 0;
    label("Driver", y); y += row_h + gap;
    label("Name",   y); y += row_h + gap;
    if (host_in_->visible()) { label("Host : Port", y); y += row_h + gap; }
    label(profile_.driver == db::DriverKind::SQLite ? "Path" : "Database", y);
    y += row_h + gap;
    if (user_in_->visible()) { label("User",     y); y += row_h + gap; }
    if (pass_in_->visible()) { label("Password", y); y += row_h + gap; }

    if (!status_.empty()) {
        ctx.draw_text(status_, content_x,
                      content_y + (380 - 50) + ascent,
                      status_error_ ? theme().error : theme().success,
                      theme().font_size);
    }
}

}  // namespace pancakes::ui
