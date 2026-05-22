#include "paths.h"

#include <filesystem>
#include <fstream>
#include <sstream>

namespace pancakes::paths {

namespace fs = std::filesystem;

std::string join(const std::string& a, const std::string& b) {
    return (fs::path(a) / b).string();
}

bool ensure_dir(const std::string& path) {
    std::error_code ec;
    fs::create_directories(path, ec);
    return !ec || fs::exists(path);
}

bool read_file(const std::string& path, std::string& out) {
    std::ifstream f(path, std::ios::binary);
    if (!f) return false;
    std::ostringstream oss;
    oss << f.rdbuf();
    out = oss.str();
    return true;
}

bool write_file(const std::string& path, const std::string& data) {
    fs::path p(path);
    if (p.has_parent_path()) {
        std::error_code ec;
        fs::create_directories(p.parent_path(), ec);
    }
    std::ofstream f(path, std::ios::binary | std::ios::trunc);
    if (!f) return false;
    f.write(data.data(), (std::streamsize)data.size());
    return f.good();
}

bool file_exists(const std::string& path) {
    std::error_code ec;
    return fs::exists(path, ec);
}

std::string basename(const std::string& path) {
    return fs::path(path).filename().string();
}

}  // namespace pancakes::paths
