// Dialog for creating/editing a database connection.
#pragma once

#include "../db/database.h"
#include "button.h"
#include "dialog.h"
#include "dropdown.h"
#include "text_input.h"

#include <functional>

namespace pancakes::ui {

class ConnectionDialog : public Dialog {
public:
    using SaveCallback = std::function<void(const db::ConnectionProfile&, bool /*test_only*/)>;

    explicit ConnectionDialog(const db::ConnectionProfile& initial,
                              SaveCallback on_save,
                              std::function<void()> on_cancel);

    void layout() override;
    void draw(DrawContext& ctx, const Rect& clip) override;

    // Show a one-line test result (info or error).
    void set_status(const std::string& msg, bool error);

private:
    void rebuild_fields();
    db::ConnectionProfile collect() const;

    db::ConnectionProfile profile_;
    SaveCallback on_save_;
    std::function<void()> on_cancel_;

    Dropdown* driver_dd_ = nullptr;
    TextInput* name_in_ = nullptr;
    TextInput* host_in_ = nullptr;
    TextInput* port_in_ = nullptr;
    TextInput* db_in_ = nullptr;
    TextInput* user_in_ = nullptr;
    TextInput* pass_in_ = nullptr;
    Button* file_btn_ = nullptr;
    Button* save_btn_ = nullptr;
    Button* test_btn_ = nullptr;
    Button* cancel_btn_ = nullptr;

    std::string status_;
    bool status_error_ = false;
};

}  // namespace pancakes::ui
