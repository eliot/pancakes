#include "string_util.h"

#include <algorithm>
#include <cctype>

namespace pancakes::strings {

std::string to_lower(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(),
                   [](unsigned char c) { return std::tolower(c); });
    return s;
}

std::string to_upper(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(),
                   [](unsigned char c) { return std::toupper(c); });
    return s;
}

std::string trim(const std::string& s) {
    size_t a = 0, b = s.size();
    while (a < b && std::isspace((unsigned char)s[a])) ++a;
    while (b > a && std::isspace((unsigned char)s[b - 1])) --b;
    return s.substr(a, b - a);
}

bool starts_with(const std::string& s, const std::string& prefix) {
    if (s.size() < prefix.size()) return false;
    return std::equal(prefix.begin(), prefix.end(), s.begin());
}

bool ends_with(const std::string& s, const std::string& suffix) {
    if (s.size() < suffix.size()) return false;
    return std::equal(suffix.rbegin(), suffix.rend(), s.rbegin());
}

bool iequals(const std::string& a, const std::string& b) {
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); ++i) {
        if (std::tolower((unsigned char)a[i]) != std::tolower((unsigned char)b[i]))
            return false;
    }
    return true;
}

std::vector<std::string> split(const std::string& s, char delim) {
    std::vector<std::string> out;
    size_t start = 0;
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] == delim) {
            out.emplace_back(s.substr(start, i - start));
            start = i + 1;
        }
    }
    out.emplace_back(s.substr(start));
    return out;
}

std::string join(const std::vector<std::string>& parts, const std::string& sep) {
    std::string out;
    for (size_t i = 0; i < parts.size(); ++i) {
        if (i) out += sep;
        out += parts[i];
    }
    return out;
}

std::string replace_all(std::string s, const std::string& from, const std::string& to) {
    if (from.empty()) return s;
    size_t pos = 0;
    while ((pos = s.find(from, pos)) != std::string::npos) {
        s.replace(pos, from.size(), to);
        pos += to.size();
    }
    return s;
}

size_t utf8_codepoint_count(const std::string& s) {
    size_t n = 0;
    for (size_t i = 0; i < s.size();) {
        i = utf8_next(s, i);
        ++n;
    }
    return n;
}

size_t utf8_byte_at_codepoint(const std::string& s, size_t cp_index) {
    size_t b = 0;
    for (size_t i = 0; i < cp_index && b < s.size(); ++i) {
        b = utf8_next(s, b);
    }
    return b;
}

size_t utf8_next(const std::string& s, size_t b) {
    if (b >= s.size()) return s.size();
    unsigned char c = (unsigned char)s[b];
    if (c < 0x80) return b + 1;
    if ((c & 0xE0) == 0xC0) return std::min(b + 2, s.size());
    if ((c & 0xF0) == 0xE0) return std::min(b + 3, s.size());
    if ((c & 0xF8) == 0xF0) return std::min(b + 4, s.size());
    return b + 1;  // Invalid; advance one byte.
}

size_t utf8_prev(const std::string& s, size_t b) {
    if (b == 0) return 0;
    --b;
    while (b > 0 && ((unsigned char)s[b] & 0xC0) == 0x80) --b;
    return b;
}

uint32_t utf8_decode(const std::string& s, size_t& b) {
    if (b >= s.size()) return 0;
    unsigned char c = (unsigned char)s[b];
    uint32_t cp = 0;
    int extra = 0;
    if (c < 0x80) { cp = c; extra = 0; }
    else if ((c & 0xE0) == 0xC0) { cp = c & 0x1F; extra = 1; }
    else if ((c & 0xF0) == 0xE0) { cp = c & 0x0F; extra = 2; }
    else if ((c & 0xF8) == 0xF0) { cp = c & 0x07; extra = 3; }
    else { ++b; return 0xFFFD; }
    ++b;
    for (int i = 0; i < extra; ++i) {
        if (b >= s.size()) return 0xFFFD;
        unsigned char cc = (unsigned char)s[b];
        if ((cc & 0xC0) != 0x80) return 0xFFFD;
        cp = (cp << 6) | (cc & 0x3F);
        ++b;
    }
    return cp;
}

void utf8_append(std::string& out, uint32_t cp) {
    if (cp < 0x80) {
        out.push_back((char)cp);
    } else if (cp < 0x800) {
        out.push_back((char)(0xC0 | (cp >> 6)));
        out.push_back((char)(0x80 | (cp & 0x3F)));
    } else if (cp < 0x10000) {
        out.push_back((char)(0xE0 | (cp >> 12)));
        out.push_back((char)(0x80 | ((cp >> 6) & 0x3F)));
        out.push_back((char)(0x80 | (cp & 0x3F)));
    } else {
        out.push_back((char)(0xF0 | (cp >> 18)));
        out.push_back((char)(0x80 | ((cp >> 12) & 0x3F)));
        out.push_back((char)(0x80 | ((cp >> 6) & 0x3F)));
        out.push_back((char)(0x80 | (cp & 0x3F)));
    }
}

}  // namespace pancakes::strings
