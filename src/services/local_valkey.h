// Pancakes-managed local Valkey/Redis server, isolated by port + dir.
#pragma once
#include <string>

namespace pancakes::services {

enum class LocalValkeyStatus { Stopped, Running, MissingBinaries };

class LocalValkey {
public:
    static LocalValkey& instance();

    const std::string& binaries_dir() const { return bin_dir_; }
    bool has_binaries() const { return !bin_dir_.empty(); }
    const std::string& server_binary_name() const { return server_name_; }

    std::string data_dir() const;
    std::string log_path() const;
    int         port() const;
    int         default_port() const { return 6379; }
    std::string connection_uri() const {
        return "redis://127.0.0.1:" + std::to_string(port());
    }

    LocalValkeyStatus status() const;
    bool is_running() const;
    int  running_pid() const;

    bool start(std::string& err);
    bool stop(std::string& err);
    std::string log_tail(size_t max_bytes = 4096) const;

private:
    LocalValkey();
    static std::string find_binaries_dir(std::string& server_name);
    std::string bin_dir_;
    std::string server_name_;   // "valkey-server" or "redis-server"
    mutable int chosen_port_ = 0;
};

}  // namespace pancakes::services
