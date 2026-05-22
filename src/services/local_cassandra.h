// Pancakes-managed local Apache Cassandra instance.
//
// Cassandra normally lives on the global filesystem (data dirs, logs, conf).
// To make it Pancakes-private we generate a minimal cassandra.yaml under our
// data dir on first start and pass CASSANDRA_CONF=<that dir>.
#pragma once
#include <string>

namespace pancakes::services {

enum class LocalCassandraStatus { Stopped, Running, MissingBinaries };

class LocalCassandra {
public:
    static LocalCassandra& instance();

    const std::string& binaries_dir() const { return bin_dir_; }
    bool has_binaries() const { return !bin_dir_.empty(); }

    std::string data_dir() const;     // root for everything
    std::string conf_dir() const;     // CASSANDRA_CONF dir
    std::string log_path() const;
    int         port() const;
    int         default_port() const { return 9042; }
    std::string connection_uri() const {
        return "cqlsh 127.0.0.1 " + std::to_string(port());
    }

    LocalCassandraStatus status() const;
    bool is_running() const;
    int  running_pid() const;

    bool start(std::string& err);
    bool stop(std::string& err);
    std::string log_tail(size_t max_bytes = 4096) const;

private:
    LocalCassandra();
    static std::string find_binaries_dir();
    bool write_conf_if_missing(std::string& err);
    std::string bin_dir_;
    mutable int chosen_port_ = 0;
};

}  // namespace pancakes::services
