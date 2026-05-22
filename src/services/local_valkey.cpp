#include "local_valkey.h"

#include "local_service.h"
#include "../util/log.h"
#include "../util/paths.h"

#include <filesystem>
#include <signal.h>

namespace pancakes::services {

namespace fs = std::filesystem;

LocalValkey& LocalValkey::instance() {
    static LocalValkey v;
    return v;
}

LocalValkey::LocalValkey() {
    bin_dir_ = find_binaries_dir(server_name_);
    log::write(log::Level::Info,
               bin_dir_.empty()
                 ? "LocalValkey: no install detected"
                 : "LocalValkey: using " + bin_dir_ + "/" + server_name_);
}

std::string LocalValkey::find_binaries_dir(std::string& server_name) {
    // Prefer Valkey (the OSS Redis fork) over Redis if both are present.
    for (const char* name : {"valkey-server", "redis-server"}) {
        std::string d = find_first_existing_dir(
            {"/opt/homebrew/opt/valkey/bin",
             "/opt/homebrew/opt/redis/bin",
             "/usr/local/opt/valkey/bin",
             "/usr/local/opt/redis/bin"},
            name);
        if (!d.empty()) { server_name = name; return d; }
        if (auto p = find_on_path(name); !p.empty()) {
            server_name = name;
            return p;
        }
    }
    return {};
}

std::string LocalValkey::data_dir() const {
    return data_dir_for("valkey-data");
}
std::string LocalValkey::log_path() const {
    return data_dir_for("") + "valkey.log";
}

int LocalValkey::port() const {
    if (chosen_port_ != 0) return chosen_port_;
    int saved = read_chosen_port(data_dir());
    chosen_port_ = saved != 0 ? saved : pick_free_port(default_port());
    return chosen_port_;
}

int LocalValkey::running_pid() const {
    int pid = read_pid_file((fs::path(data_dir()) / "valkey.pid").string());
    return is_pid_alive(pid) ? pid : 0;
}

bool LocalValkey::is_running() const { return running_pid() > 0; }

LocalValkeyStatus LocalValkey::status() const {
    if (!has_binaries()) return LocalValkeyStatus::MissingBinaries;
    return is_running() ? LocalValkeyStatus::Running : LocalValkeyStatus::Stopped;
}

bool LocalValkey::start(std::string& err) {
    if (!has_binaries()) {
        err = "Valkey/Redis not found. Install via 'brew install valkey'.";
        return false;
    }
    if (is_running()) return true;
    paths::ensure_dir(data_dir());

    int p = port();
    if (!tcp_port_available(p)) {
        chosen_port_ = pick_free_port(default_port());
        p = chosen_port_;
    }
    write_chosen_port(data_dir(), p);

    std::string server = bin_dir_ + "/" + server_name_;
    // CLI args take precedence over any system-wide config — that's what we
    // want to keep this instance fully self-contained.
    std::string cmd = "\"" + server + "\""
        " --port " + std::to_string(p) +
        " --dir \"" + data_dir() + "\""
        " --daemonize yes"
        " --pidfile \"" + data_dir() + "/valkey.pid\""
        " --logfile \"" + log_path() + "\""
        " --bind 127.0.0.1";
    std::string output;
    int rc = run_capture(cmd, output);
    if (rc != 0) {
        err = std::string(server_name_.c_str()) + " failed to start: " +
              trim_trailing_ws(output);
        return false;
    }
    return true;
}

bool LocalValkey::stop(std::string& err) {
    if (!is_running()) return true;
    int pid = running_pid();
    if (kill(pid, SIGTERM) != 0) {
        err = "kill failed";
        return false;
    }
    return true;
}

std::string LocalValkey::log_tail(size_t max_bytes) const {
    return tail_file(log_path(), max_bytes);
}

}  // namespace pancakes::services
