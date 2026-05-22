#include "log.h"

#include <cstdio>
#include <ctime>
#include <mutex>

namespace pancakes::log {

namespace {
std::mutex g_mu;
const char* level_str(Level l) {
    switch (l) {
        case Level::Debug: return "DBG";
        case Level::Info:  return "INF";
        case Level::Warn:  return "WRN";
        case Level::Error: return "ERR";
    }
    return "?";
}
}  // namespace

void write(Level lvl, const std::string& msg) {
    std::lock_guard<std::mutex> lock(g_mu);
    std::time_t t = std::time(nullptr);
    std::tm tm{};
#if defined(_WIN32)
    localtime_s(&tm, &t);
#else
    localtime_r(&t, &tm);
#endif
    char ts[32];
    std::strftime(ts, sizeof(ts), "%H:%M:%S", &tm);
    std::fprintf(stderr, "[%s %s] %s\n", ts, level_str(lvl), msg.c_str());
    std::fflush(stderr);
}

}  // namespace pancakes::log
