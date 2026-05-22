#include "local_mysql.h"

#include "local_service.h"
#include "../util/log.h"
#include "../util/paths.h"

#include <filesystem>
#include <signal.h>

namespace pancakes::services {

namespace fs = std::filesystem;

LocalMysql& LocalMysql::instance() {
    static LocalMysql m;
    return m;
}

LocalMysql::LocalMysql() {
    bin_dir_ = find_binaries_dir();
    log::write(log::Level::Info,
               bin_dir_.empty() ? "LocalMysql: no install detected"
                                : "LocalMysql: using " + bin_dir_);
}

std::string LocalMysql::find_binaries_dir() {
    std::string d = find_first_existing_dir(
        {"/opt/homebrew/opt/mariadb/bin",
         "/opt/homebrew/opt/mysql/bin",
         "/opt/homebrew/opt/mysql-client/bin",
         "/usr/local/opt/mariadb/bin",
         "/usr/local/opt/mysql/bin",
         "/usr/local/opt/mysql-client/bin"},
        "mysqld");
    if (!d.empty()) return d;
    // Fall back to whatever is on PATH.
    if (auto p = find_on_path("mysqld"); !p.empty()) return p;
    return {};
}

std::string LocalMysql::data_dir() const {
    return data_dir_for("mysql-data");
}

std::string LocalMysql::log_path() const {
    return data_dir_for("") + "mysql.log";
}

int LocalMysql::port() const {
    if (chosen_port_ != 0) return chosen_port_;
    int saved = read_chosen_port(data_dir());
    chosen_port_ = saved != 0 ? saved : pick_free_port(default_port());
    return chosen_port_;
}

int LocalMysql::running_pid() const {
    int pid = read_pid_file((fs::path(data_dir()) / "mysqld.pid").string());
    return is_pid_alive(pid) ? pid : 0;
}

bool LocalMysql::is_running() const { return running_pid() > 0; }

LocalMysqlStatus LocalMysql::status() const {
    if (!has_binaries()) return LocalMysqlStatus::MissingBinaries;
    return is_running() ? LocalMysqlStatus::Running : LocalMysqlStatus::Stopped;
}

bool LocalMysql::run_init_if_needed(std::string& err) {
    // mysqld lays down a `mysql` system database during --initialize. We use
    // its presence as the "already-initialized" sentinel.
    if (paths::file_exists(data_dir() + "/mysql/db.opt") ||
        paths::file_exists(data_dir() + "/mysql/general_log.CSM") ||
        paths::file_exists(data_dir() + "/auto.cnf")) {
        return true;
    }
    paths::ensure_dir(data_dir());

    std::string mysqld = bin_dir_ + "/mysqld";
    if (!paths::file_exists(mysqld)) {
        err = "mysqld not found at " + mysqld;
        return false;
    }

    // --initialize-insecure leaves the root account with no password — the
    // canonical setup for a dev-local cluster on a unique port.
    std::string cmd = "\"" + mysqld + "\""
        " --initialize-insecure"
        " --datadir=\"" + data_dir() + "\""
        " --log-error=\"" + log_path() + "\"";
    log::write(log::Level::Info, "LocalMysql: initializing data dir");
    std::string output;
    int rc = run_capture(cmd, output);
    if (rc != 0) {
        err = "mysqld --initialize failed: " + trim_trailing_ws(output);
        return false;
    }
    return true;
}

bool LocalMysql::start(std::string& err) {
    if (!has_binaries()) {
        err = "MySQL/MariaDB not found. "
              "Install via 'brew install mariadb' or 'brew install mysql'.";
        return false;
    }
    if (is_running()) return true;
    if (!run_init_if_needed(err)) return false;

    int p = port();
    if (!tcp_port_available(p)) {
        chosen_port_ = pick_free_port(default_port());
        p = chosen_port_;
    }
    write_chosen_port(data_dir(), p);

    std::string mysqld = bin_dir_ + "/mysqld";
    // --daemonize forks the server. --socket lives under our data dir so it
    // doesn't collide with /tmp/mysql.sock owned by another instance.
    std::string cmd = "\"" + mysqld + "\""
        " --daemonize"
        " --datadir=\"" + data_dir() + "\""
        " --port=" + std::to_string(p) +
        " --socket=\"" + data_dir() + "/mysqld.sock\""
        " --pid-file=\"" + data_dir() + "/mysqld.pid\""
        " --log-error=\"" + log_path() + "\""
        " --bind-address=127.0.0.1";
    log::write(log::Level::Info, "LocalMysql: starting on port " +
                                  std::to_string(p));
    std::string output;
    int rc = run_capture(cmd, output);
    if (rc != 0) {
        err = "mysqld start failed: " + trim_trailing_ws(output);
        std::string tail = log_tail(1024);
        if (!tail.empty()) err += " | log: " + trim_trailing_ws(tail);
        return false;
    }
    return true;
}

bool LocalMysql::stop(std::string& err) {
    if (!is_running()) return true;
    int pid = running_pid();
    // SIGTERM gives MySQL a graceful flush; we don't fall back to SIGKILL
    // since the user can re-issue the click if needed.
    if (kill(pid, SIGTERM) != 0) {
        err = "kill(" + std::to_string(pid) + ", SIGTERM) failed";
        return false;
    }
    return true;
}

std::string LocalMysql::log_tail(size_t max_bytes) const {
    return tail_file(log_path(), max_bytes);
}

}  // namespace pancakes::services
