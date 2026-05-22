#include "local_mongo.h"

#include "local_service.h"
#include "../util/log.h"
#include "../util/paths.h"

#include <filesystem>
#include <signal.h>

namespace pancakes::services {

namespace fs = std::filesystem;

LocalMongo& LocalMongo::instance() {
    static LocalMongo m;
    return m;
}

LocalMongo::LocalMongo() {
    bin_dir_ = find_binaries_dir();
    log::write(log::Level::Info,
               bin_dir_.empty() ? "LocalMongo: no install detected"
                                : "LocalMongo: using " + bin_dir_);
}

std::string LocalMongo::find_binaries_dir() {
    std::string d = find_first_existing_dir(
        {"/opt/homebrew/opt/mongodb-community/bin",
         "/usr/local/opt/mongodb-community/bin",
         "/opt/homebrew/opt/mongodb/bin",
         "/usr/local/opt/mongodb/bin"},
        "mongod");
    if (!d.empty()) return d;
    return find_on_path("mongod");
}

std::string LocalMongo::data_dir() const { return data_dir_for("mongo-data"); }
std::string LocalMongo::log_path() const { return data_dir_for("") + "mongo.log"; }

int LocalMongo::port() const {
    if (chosen_port_ != 0) return chosen_port_;
    int saved = read_chosen_port(data_dir());
    chosen_port_ = saved != 0 ? saved : pick_free_port(default_port());
    return chosen_port_;
}

int LocalMongo::running_pid() const {
    int pid = read_pid_file((fs::path(data_dir()) / "mongod.pid").string());
    return is_pid_alive(pid) ? pid : 0;
}

bool LocalMongo::is_running() const { return running_pid() > 0; }

LocalMongoStatus LocalMongo::status() const {
    if (!has_binaries()) return LocalMongoStatus::MissingBinaries;
    return is_running() ? LocalMongoStatus::Running : LocalMongoStatus::Stopped;
}

bool LocalMongo::start(std::string& err) {
    if (!has_binaries()) {
        err = "MongoDB not found. "
              "Install via 'brew tap mongodb/brew && brew install mongodb-community'.";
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

    std::string mongod = bin_dir_ + "/mongod";
    std::string cmd = "\"" + mongod + "\""
        " --fork"
        " --dbpath \"" + data_dir() + "\""
        " --port " + std::to_string(p) +
        " --bind_ip 127.0.0.1"
        " --logpath \"" + log_path() + "\""
        " --pidfilepath \"" + data_dir() + "/mongod.pid\"";
    std::string output;
    int rc = run_capture(cmd, output);
    if (rc != 0) {
        err = "mongod start failed: " + trim_trailing_ws(output);
        return false;
    }
    return true;
}

bool LocalMongo::stop(std::string& err) {
    if (!is_running()) return true;
    int pid = running_pid();
    if (kill(pid, SIGTERM) != 0) {
        err = "kill failed";
        return false;
    }
    return true;
}

std::string LocalMongo::log_tail(size_t max_bytes) const {
    return tail_file(log_path(), max_bytes);
}

}  // namespace pancakes::services
