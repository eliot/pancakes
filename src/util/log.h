#pragma once

#include <string>
#include <sstream>

namespace pancakes::log {

enum class Level { Debug, Info, Warn, Error };

void write(Level lvl, const std::string& msg);

template <typename... Args>
std::string fmt(Args&&... args) {
    std::ostringstream oss;
    (oss << ... << args);
    return oss.str();
}

#define PLOG_INFO(...)  ::pancakes::log::write(::pancakes::log::Level::Info,  ::pancakes::log::fmt(__VA_ARGS__))
#define PLOG_WARN(...)  ::pancakes::log::write(::pancakes::log::Level::Warn,  ::pancakes::log::fmt(__VA_ARGS__))
#define PLOG_ERROR(...) ::pancakes::log::write(::pancakes::log::Level::Error, ::pancakes::log::fmt(__VA_ARGS__))
#define PLOG_DEBUG(...) ::pancakes::log::write(::pancakes::log::Level::Debug, ::pancakes::log::fmt(__VA_ARGS__))

}  // namespace pancakes::log
