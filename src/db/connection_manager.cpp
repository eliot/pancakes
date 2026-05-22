#include "connection_manager.h"

#include "../util/json.h"
#include "../util/log.h"
#include "../util/paths.h"

#include <chrono>
#include <random>
#include <sstream>

namespace pancakes::db {

namespace {

std::string make_id() {
    static std::mt19937_64 rng{
        static_cast<uint64_t>(
            std::chrono::steady_clock::now().time_since_epoch().count())};
    uint64_t a = rng();
    uint64_t b = rng();
    char buf[33];
    std::snprintf(buf, sizeof(buf), "%016llx%016llx",
                  (unsigned long long)a, (unsigned long long)b);
    return std::string(buf, 32);
}

}  // namespace

const char* driver_kind_name(DriverKind k) {
    switch (k) {
        case DriverKind::SQLite:   return "sqlite";
        case DriverKind::Postgres: return "postgres";
        case DriverKind::MySQL:    return "mysql";
        case DriverKind::DuckDB:   return "duckdb";
        default:                   return "unknown";
    }
}

DriverKind driver_kind_from_name(const std::string& s) {
    if (s == "sqlite") return DriverKind::SQLite;
    if (s == "postgres" || s == "postgresql") return DriverKind::Postgres;
    if (s == "mysql" || s == "mariadb") return DriverKind::MySQL;
    if (s == "duckdb") return DriverKind::DuckDB;
    return DriverKind::Unknown;
}

namespace {
struct DriverRegistry {
    std::vector<std::unique_ptr<Driver>> drivers;
};
DriverRegistry& registry() {
    static DriverRegistry r;
    return r;
}
}  // namespace

void register_driver(std::unique_ptr<Driver> d) {
    registry().drivers.emplace_back(std::move(d));
}

Driver* find_driver(DriverKind k) {
    for (auto& d : registry().drivers) {
        if (d->kind() == k) return d.get();
    }
    return nullptr;
}

std::vector<Driver*> all_drivers() {
    std::vector<Driver*> out;
    for (auto& d : registry().drivers) out.push_back(d.get());
    return out;
}

ConnectionManager::ConnectionManager(std::string config_path)
    : path_(std::move(config_path)) {}

void ConnectionManager::load() {
    profiles_.clear();
    std::string raw;
    if (!paths::read_file(path_, raw)) return;
    json::Value root;
    std::string err;
    if (!json::decode(raw, root, &err)) {
        PLOG_WARN("Bad connections.json: ", err);
        return;
    }
    if (!root.is_array()) return;
    for (const auto& item : root.array()) {
        if (!item.is_object()) continue;
        ConnectionProfile p;
        p.id       = item.at("id").as_string();
        p.name     = item.at("name").as_string();
        p.driver   = driver_kind_from_name(item.at("driver").as_string());
        p.host     = item.at("host").as_string();
        p.port     = item.at("port").as_int();
        p.database = item.at("database").as_string();
        p.user     = item.at("user").as_string();
        p.password = item.at("password").as_string();
        if (item.has("options") && item.at("options").is_object()) {
            for (const auto& [k, v] : item.at("options").object()) {
                p.options[k] = v.as_string();
            }
        }
        if (p.id.empty()) p.id = make_id();
        profiles_.push_back(std::move(p));
    }
}

void ConnectionManager::save() const {
    json::Value root = json::Value::make_array();
    for (const auto& p : profiles_) {
        json::Value v = json::Value::make_object();
        v["id"]       = p.id;
        v["name"]     = p.name;
        v["driver"]   = std::string(driver_kind_name(p.driver));
        v["host"]     = p.host;
        v["port"]     = p.port;
        v["database"] = p.database;
        v["user"]     = p.user;
        v["password"] = p.password;
        json::Value opts = json::Value::make_object();
        for (const auto& [k, val] : p.options) opts[k] = val;
        v["options"] = opts;
        root.push_back(v);
    }
    std::string text = json::encode(root, /*pretty=*/true);
    if (!paths::write_file(path_, text)) {
        PLOG_WARN("Failed to write connections.json to ", path_);
    }
}

std::string ConnectionManager::upsert(ConnectionProfile p) {
    if (p.id.empty()) p.id = make_id();
    for (auto& existing : profiles_) {
        if (existing.id == p.id) {
            existing = p;
            save();
            return p.id;
        }
    }
    profiles_.emplace_back(p);
    save();
    return p.id;
}

void ConnectionManager::remove(const std::string& id) {
    profiles_.erase(
        std::remove_if(profiles_.begin(), profiles_.end(),
                       [&](const ConnectionProfile& p) { return p.id == id; }),
        profiles_.end());
    live_.erase(id);
    save();
}

Connection* ConnectionManager::open(const std::string& id, std::string& err) {
    if (auto it = live_.find(id); it != live_.end() && it->second->is_open()) {
        return it->second.get();
    }
    const ConnectionProfile* profile = nullptr;
    for (const auto& p : profiles_) if (p.id == id) { profile = &p; break; }
    if (!profile) { err = "Unknown connection id"; return nullptr; }
    Driver* driver = find_driver(profile->driver);
    if (!driver) { err = "Driver not available"; return nullptr; }
    auto conn = driver->connect(*profile, err);
    if (!conn) return nullptr;
    Connection* raw = conn.get();
    live_[id] = std::move(conn);
    return raw;
}

Connection* ConnectionManager::connection_for(const std::string& id) const {
    auto it = live_.find(id);
    return it == live_.end() ? nullptr : it->second.get();
}

void ConnectionManager::close(const std::string& id) {
    live_.erase(id);
}

}  // namespace pancakes::db
