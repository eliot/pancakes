// Tracks the user's saved connection profiles plus their currently active
// connections. Persistence is JSON in the platform's data directory.
#pragma once

#include "database.h"

#include <memory>
#include <string>
#include <vector>

namespace pancakes::db {

class ConnectionManager {
public:
    // `config_path` is the JSON file where saved profiles are persisted.
    explicit ConnectionManager(std::string config_path);

    void load();
    void save() const;

    const std::vector<ConnectionProfile>& profiles() const { return profiles_; }

    // Adds or updates by id. Returns the stored id (assigned for new entries).
    std::string upsert(ConnectionProfile p);
    void remove(const std::string& id);

    // Open a profile and remember the connection. Returns nullptr on failure
    // and fills `err`.
    Connection* open(const std::string& id, std::string& err);
    Connection* connection_for(const std::string& id) const;
    void close(const std::string& id);

private:
    std::string path_;
    std::vector<ConnectionProfile> profiles_;

    // id -> live connection. Owned here, raw-pointer-borrowed by callers.
    std::map<std::string, std::unique_ptr<Connection>> live_;
};

}  // namespace pancakes::db
