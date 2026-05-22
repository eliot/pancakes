// Manages a Pancakes-owned local PostgreSQL instance. We don't bundle any
// Postgres binaries — instead we look for a few well-known install locations
// (Postgres.app, Homebrew, the user's $PATH) and shell out to `initdb` /
// `pg_ctl`.
//
// State is kept in a private data directory under the Pancakes data dir, so
// the local instance is isolated from any system Postgres the user already
// runs.
#pragma once

#include <string>

namespace pancakes::services {

enum class LocalPgStatus {
    Stopped,
    Running,
    MissingBinaries,   // No usable postgres install found.
};

class LocalPg {
public:
    static LocalPg& instance();

    // Where the postgres/initdb/pg_ctl binaries live. Empty if no install
    // was located.
    const std::string& binaries_dir() const { return bin_dir_; }
    bool has_binaries() const { return !bin_dir_.empty(); }

    // Pancakes-owned cluster on disk and its TCP port. The port is chosen
    // lazily — we prefer the standard 5432, falling back upward to the next
    // free port if it's in use. Persisted in <data_dir>/pancakes_port.txt
    // so subsequent app launches reuse the same port.
    std::string data_dir() const;
    std::string log_path() const;
    int         port() const;
    int         default_port() const { return 5432; }
    std::string default_user() const { return "pancakes"; }
    std::string default_database() const { return "postgres"; }

    LocalPgStatus status() const;
    bool          is_running() const;
    int           running_pid() const;

    // Start/stop. start() runs initdb on first invocation. err is filled in
    // on failure with a single-line message suitable for UI display.
    bool start(std::string& err);
    bool stop(std::string& err);

    // Returns the last 4KB of the postgres log, useful for diagnostics.
    std::string log_tail(size_t max_bytes = 4096) const;

private:
    LocalPg();
    static std::string find_binaries_dir();
    bool run_initdb_if_needed(std::string& err);

    std::string bin_dir_;
    mutable int chosen_port_ = 0;
};

}  // namespace pancakes::services
