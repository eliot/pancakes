#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace pancakes::strings {

std::string to_lower(std::string s);
std::string to_upper(std::string s);
std::string trim(const std::string& s);
bool starts_with(const std::string& s, const std::string& prefix);
bool ends_with(const std::string& s, const std::string& suffix);
bool iequals(const std::string& a, const std::string& b);
std::vector<std::string> split(const std::string& s, char delim);
std::string join(const std::vector<std::string>& parts, const std::string& sep);
std::string replace_all(std::string s, const std::string& from, const std::string& to);

// UTF-8 helpers.
// Returns the byte index of the start of the codepoint at `cp_index`,
// or s.size() if past the end.
size_t utf8_byte_at_codepoint(const std::string& s, size_t cp_index);
// Returns the codepoint count.
size_t utf8_codepoint_count(const std::string& s);
// Step forward/backward one codepoint from byte index `b`.
size_t utf8_next(const std::string& s, size_t b);
size_t utf8_prev(const std::string& s, size_t b);
// Decode the codepoint starting at byte index b. Advances b past it.
uint32_t utf8_decode(const std::string& s, size_t& b);
// Append a codepoint as UTF-8 bytes.
void utf8_append(std::string& out, uint32_t cp);

}  // namespace pancakes::strings
