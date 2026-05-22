#pragma once

#include <string>

namespace pancakes::paths {

// Joins path segments with the platform separator.
std::string join(const std::string& a, const std::string& b);

// Ensures a directory exists (creates parents as needed).
bool ensure_dir(const std::string& path);

bool read_file(const std::string& path, std::string& out);
bool write_file(const std::string& path, const std::string& data);
bool file_exists(const std::string& path);

// Returns the basename (last segment) of `path`.
std::string basename(const std::string& path);

}  // namespace pancakes::paths
