#include "app.h"

#include "db/drivers/sqlite_driver.h"
#include "platform/platform.h"
#include "util/log.h"
#include "util/paths.h"

namespace pancakes {

std::string App::default_config_path() {
    return paths::join(platform().data_dir(), "connections.json");
}

App::App() : manager_(default_config_path()) {
#if PANCAKES_HAS_SQLITE
    db::drivers::register_sqlite();
#endif
    manager_.load();
}

App::~App() = default;

int App::run() {
    auto win = platform().create_window("Pancakes", 1280, 800);
    main_ = std::make_unique<ui::MainWindow>(std::move(win), &manager_);
    main_->initialize();
    PLOG_INFO("Pancakes started");
    return platform().run();
}

}  // namespace pancakes
