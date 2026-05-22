#include "local_cassandra.h"

#include "local_service.h"
#include "../util/log.h"
#include "../util/paths.h"

#include <filesystem>
#include <fstream>
#include <signal.h>
#include <sstream>
#include <unistd.h>

namespace pancakes::services {

namespace fs = std::filesystem;

LocalCassandra& LocalCassandra::instance() {
    static LocalCassandra c;
    return c;
}

LocalCassandra::LocalCassandra() {
    bin_dir_ = find_binaries_dir();
    log::write(log::Level::Info,
               bin_dir_.empty() ? "LocalCassandra: no install detected"
                                : "LocalCassandra: using " + bin_dir_);
}

std::string LocalCassandra::find_binaries_dir() {
    std::string d = find_first_existing_dir(
        {"/opt/homebrew/opt/cassandra/bin",
         "/usr/local/opt/cassandra/bin",
         "/opt/homebrew/opt/cassandra/libexec/bin",
         "/usr/local/opt/cassandra/libexec/bin"},
        "cassandra");
    if (!d.empty()) return d;
    return find_on_path("cassandra");
}

std::string LocalCassandra::data_dir() const {
    return data_dir_for("cassandra-data");
}
std::string LocalCassandra::conf_dir() const {
    std::string d = data_dir() + "/conf";
    paths::ensure_dir(d);
    return d;
}
std::string LocalCassandra::log_path() const {
    return data_dir_for("") + "cassandra.log";
}

int LocalCassandra::port() const {
    if (chosen_port_ != 0) return chosen_port_;
    int saved = read_chosen_port(data_dir());
    chosen_port_ = saved != 0 ? saved : pick_free_port(default_port());
    return chosen_port_;
}

int LocalCassandra::running_pid() const {
    int pid = read_pid_file((fs::path(data_dir()) / "cassandra.pid").string());
    return is_pid_alive(pid) ? pid : 0;
}
bool LocalCassandra::is_running() const { return running_pid() > 0; }

LocalCassandraStatus LocalCassandra::status() const {
    if (!has_binaries()) return LocalCassandraStatus::MissingBinaries;
    return is_running() ? LocalCassandraStatus::Running
                        : LocalCassandraStatus::Stopped;
}

bool LocalCassandra::write_conf_if_missing(std::string& err) {
    // Always (re)write so the YAML's port always matches our chosen port.
    // Cassandra needs three sequential free ports: native, storage, ssl.
    int native_port  = port();
    int storage_port = native_port + 1;
    int ssl_port     = native_port + 2;
    std::string yaml = conf_dir() + "/cassandra.yaml";

    std::ostringstream y;
    y << "cluster_name: 'Pancakes Local'\n"
      << "num_tokens: 16\n"
      << "data_file_directories:\n"
      << "  - " << data_dir() << "/data\n"
      << "commitlog_directory: " << data_dir() << "/commitlog\n"
      << "saved_caches_directory: " << data_dir() << "/saved_caches\n"
      << "hints_directory: " << data_dir() << "/hints\n"
      << "endpoint_snitch: SimpleSnitch\n"
      << "rpc_address: 127.0.0.1\n"
      << "broadcast_rpc_address: 127.0.0.1\n"
      << "listen_address: 127.0.0.1\n"
      << "native_transport_port: " << native_port  << "\n"
      << "storage_port: "          << storage_port << "\n"
      << "ssl_storage_port: "      << ssl_port     << "\n"
      << "start_native_transport: true\n"
      << "seed_provider:\n"
      << "  - class_name: org.apache.cassandra.locator.SimpleSeedProvider\n"
      << "    parameters:\n"
      << "      - seeds: \"127.0.0.1:" << storage_port << "\"\n"
      << "commitlog_sync: periodic\n"
      << "commitlog_sync_period_in_ms: 10000\n"
      << "partitioner: org.apache.cassandra.dht.Murmur3Partitioner\n";
    std::ofstream out(yaml);
    if (!out) { err = "couldn't write cassandra.yaml"; return false; }
    out << y.str();
    return true;
}

bool LocalCassandra::start(std::string& err) {
    if (!has_binaries()) {
        err = "Cassandra not found. Install via 'brew install cassandra' "
              "(requires Java).";
        return false;
    }
    if (is_running()) return true;

    paths::ensure_dir(data_dir() + "/data");
    paths::ensure_dir(data_dir() + "/commitlog");
    paths::ensure_dir(data_dir() + "/saved_caches");
    paths::ensure_dir(data_dir() + "/hints");

    // Reserve a 3-port window (native + storage + ssl). If any of those is
    // taken, slide the whole window up.
    auto window_free = [](int base) {
        return tcp_port_available(base) &&
               tcp_port_available(base + 1) &&
               tcp_port_available(base + 2);
    };
    int p = port();
    if (!window_free(p)) {
        for (int off = 0; off <= 200; off += 3) {
            int candidate = default_port() + off;
            if (window_free(candidate)) { chosen_port_ = candidate; break; }
        }
        if (!window_free(chosen_port_)) {
            err = "couldn't find 3 free sequential ports starting at " +
                  std::to_string(default_port());
            return false;
        }
    }
    write_chosen_port(data_dir(), chosen_port_ ? chosen_port_ : p);

    if (!write_conf_if_missing(err)) return false;

    std::string cassandra = bin_dir_ + "/cassandra";
    // CASSANDRA_CONF tells the launcher where to find cassandra.yaml; we
    // also redirect stdout/stderr to our log because Cassandra is chatty
    // during startup.
    std::string cmd =
        "CASSANDRA_CONF=\"" + conf_dir() + "\" "
        "\"" + cassandra + "\""
        " -p \"" + data_dir() + "/cassandra.pid\""
        " -R"
        " > \"" + log_path() + "\" 2>&1";
    std::string output;
    int rc = run_capture(cmd, output);
    if (rc != 0) {
        err = "cassandra failed to start: " + trim_trailing_ws(output);
        std::string tail = log_tail(1024);
        if (!tail.empty()) err += " | log: " + trim_trailing_ws(tail);
        return false;
    }
    return true;
}

bool LocalCassandra::stop(std::string& err) {
    if (!is_running()) return true;
    int pid = running_pid();
    if (kill(pid, SIGTERM) != 0) {
        err = "kill failed";
        return false;
    }
    return true;
}

std::string LocalCassandra::log_tail(size_t max_bytes) const {
    return tail_file(log_path(), max_bytes);
}

}  // namespace pancakes::services
