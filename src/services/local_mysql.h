// Pancakes-managed local MySQL/MariaDB instance, isolated by port + data dir.
#pragma once

#include <string>

namespace pancakes::services {

enum class LocalMysqlStatus { Stopped, Running, MissingBinaries };

class LocalMysql {
public:
    static LocalMysql& instance();

    const std::string& binaries_dir() const { return bin_dir_; }
    bool has_binaries() const { return !bin_dir_.empty(); }

    std::string data_dir() const;
    std::string log_path() const;
    int         port() const;
    int         default_port() const { return 3306; }
    std::string default_user() const { return "root"; }
    std::string default_database() const { return "mysql"; }

    LocalMysqlStatus status() const;
    bool is_running() const;
    int  running_pid() const;

    bool start(std::string& err);
    bool stop(std::string& err);
    std::string log_tail(size_t max_bytes = 4096) const;

private:
    LocalMysql();
    static std::string find_binaries_dir();
    bool run_init_if_needed(std::string& err);
    std::string bin_dir_;
    mutable int chosen_port_ = 0;
};

}  // namespace pancakes::services
