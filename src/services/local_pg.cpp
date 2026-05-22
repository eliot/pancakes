#include "local_pg.h"

#include "local_service.h"
#include "../util/log.h"
#include "../util/paths.h"

#include <filesystem>

namespace pancakes::services {

namespace fs = std::filesystem;

LocalPg& LocalPg::instance() {
    static LocalPg p;
    return p;
}

LocalPg::LocalPg() {
    bin_dir_ = find_binaries_dir();
    if (bin_dir_.empty()) {
        log::write(log::Level::Info,
                   "LocalPg: no postgres install detected");
    } else {
        log::write(log::Level::Info,
                   "LocalPg: using postgres at " + bin_dir_);
    }
}

std::string LocalPg::find_binaries_dir() {
    std::error_code ec;

    // 1. Postgres.app (the most common GUI install on macOS).
    {
        fs::path latest = "/Applications/Postgres.app/Contents/Versions/latest/bin";
        if (fs::exists(latest / "postgres", ec) &&
            fs::exists(latest / "pg_ctl", ec) &&
            fs::exists(latest / "initdb", ec)) {
            return latest.string();
        }
        for (const char* v : {"17", "16", "15", "14", "13", "12"}) {
            fs::path p = std::string("/Applications/Postgres.app/Contents/Versions/") +
                         v + "/bin";
            if (fs::exists(p / "postgres", ec)) return p.string();
        }
    }

    // 2. Homebrew.
    for (const char* base : {"/opt/homebrew/opt", "/usr/local/opt"}) {
        for (const char* v : {"@17", "@16", "@15", "@14", ""}) {
            fs::path p = std::string(base) + "/postgresql" + v + "/bin";
            if (fs::exists(p / "postgres", ec)) return p.string();
        }
    }

    // 3. $PATH — shell out so we honor the user's environment.
    std::string p = find_on_path("postgres");
    if (!p.empty()) return p;
    return {};
}

std::string LocalPg::data_dir() const {
    return data_dir_for("postgres-data");
}

std::string LocalPg::log_path() const {
    return data_dir_for("") + "postgres.log";
}

int LocalPg::port() const {
    if (chosen_port_ != 0) return chosen_port_;
    int saved = read_chosen_port(data_dir());
    if (saved != 0) {
        chosen_port_ = saved;
        return chosen_port_;
    }
    chosen_port_ = pick_free_port(default_port());
    return chosen_port_;
}

int LocalPg::running_pid() const {
    int pid = read_pid_file((fs::path(data_dir()) / "postmaster.pid").string());
    return is_pid_alive(pid) ? pid : 0;
}

bool LocalPg::is_running() const { return running_pid() > 0; }

LocalPgStatus LocalPg::status() const {
    if (!has_binaries()) return LocalPgStatus::MissingBinaries;
    return is_running() ? LocalPgStatus::Running : LocalPgStatus::Stopped;
}

bool LocalPg::run_initdb_if_needed(std::string& err) {
    if (paths::file_exists(data_dir() + "/PG_VERSION")) return true;

    paths::ensure_dir(data_dir());
    std::string initdb = bin_dir_ + "/initdb";
    if (!paths::file_exists(initdb)) {
        err = "initdb not found at " + initdb;
        return false;
    }
    std::string cmd = "\"" + initdb + "\""
        " -D \"" + data_dir() + "\""
        " -U " + default_user() +
        " --auth-local=trust"
        " --auth-host=trust"
        " -E UTF8"
        " --no-locale";
    log::write(log::Level::Info, "LocalPg: running initdb");
    std::string output;
    int rc = run_capture(cmd, output);
    if (rc != 0) {
        err = "initdb failed: " + trim_trailing_ws(output);
        return false;
    }
    return true;
}

bool LocalPg::start(std::string& err) {
    if (!has_binaries()) {
        err = "PostgreSQL binaries not found. "
              "Install Postgres.app or run "
              "'brew install postgresql@17'.";
        return false;
    }
    if (is_running()) return true;
    if (!run_initdb_if_needed(err)) return false;

    // Re-resolve the port before launch: if our saved port is now occupied
    // by something else, slide up to the next free one and persist that.
    int p = port();
    if (!tcp_port_available(p)) {
        chosen_port_ = pick_free_port(default_port());
        p = chosen_port_;
    }
    write_chosen_port(data_dir(), p);

    std::string pg_ctl = bin_dir_ + "/pg_ctl";
    if (!paths::file_exists(pg_ctl)) {
        err = "pg_ctl not found at " + pg_ctl;
        return false;
    }

    // The -o argument is whitespace-tokenized by pg_ctl, so any path passed
    // through it would break on macOS' "Application Support". We deliberately
    // skip -k <socket_dir> here: the unique port (54320) already gives us a
    // distinct /tmp/.s.PGSQL.54320 unix socket, so collisions with another
    // postgres on the same machine aren't possible.
    std::string cmd = "\"" + pg_ctl + "\""
        " -D \"" + data_dir() + "\""
        " -l \"" + log_path() + "\""
        " -o \"-p " + std::to_string(p) + "\""
        " -w start";
    log::write(log::Level::Info, "LocalPg: starting cluster on port " +
                                  std::to_string(p));
    std::string output;
    int rc = run_capture(cmd, output);
    if (rc != 0) {
        err = "pg_ctl start failed: " + trim_trailing_ws(output);
        // Add a tail of the log if available — these errors are usually
        // about permissions or port conflicts, both of which surface in the
        // log.
        std::string tail = log_tail(1024);
        if (!tail.empty()) err += " | log: " + trim_trailing_ws(tail);
        return false;
    }
    return true;
}

bool LocalPg::stop(std::string& err) {
    if (!is_running()) return true;
    std::string pg_ctl = bin_dir_ + "/pg_ctl";
    std::string cmd = "\"" + pg_ctl + "\""
        " -D \"" + data_dir() + "\""
        " -m fast"
        " -w stop";
    std::string output;
    int rc = run_capture(cmd, output);
    if (rc != 0) {
        err = "pg_ctl stop failed: " + trim_trailing_ws(output);
        return false;
    }
    return true;
}

std::string LocalPg::log_tail(size_t max_bytes) const {
    return tail_file(log_path(), max_bytes);
}

}  // namespace pancakes::services
