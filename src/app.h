#pragma once

#include "db/connection_manager.h"
#include "ui/main_window.h"

#include <memory>

namespace pancakes {

class App {
public:
    App();
    ~App();
    int run();

private:
    static std::string default_config_path();

    db::ConnectionManager manager_;
    std::unique_ptr<ui::MainWindow> main_;
};

}  // namespace pancakes
