// Pancakes-managed local MongoDB instance.
#pragma once
#include <string>

namespace pancakes::services {

enum class LocalMongoStatus { Stopped, Running, MissingBinaries };

class LocalMongo {
public:
    static LocalMongo& instance();

    const std::string& binaries_dir() const { return bin_dir_; }
    bool has_binaries() const { return !bin_dir_.empty(); }

    std::string data_dir() const;
    std::string log_path() const;
    int         port() const;
    int         default_port() const { return 27017; }
    std::string connection_uri() const {
        return "mongodb://127.0.0.1:" + std::to_string(port());
    }

    LocalMongoStatus status() const;
    bool is_running() const;
    int  running_pid() const;

    bool start(std::string& err);
    bool stop(std::string& err);
    std::string log_tail(size_t max_bytes = 4096) const;

private:
    LocalMongo();
    static std::string find_binaries_dir();
    std::string bin_dir_;
    mutable int chosen_port_ = 0;
};

}  // namespace pancakes::services
