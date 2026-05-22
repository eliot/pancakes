#include "platform.h"

#include <cstdlib>
#include <filesystem>
#include <stdexcept>

namespace pancakes {

// Each platform backend defines a global Platform instance and registers it
// here. We keep a static pointer to avoid order-of-init issues across TUs.
namespace detail {
static Platform* g_platform = nullptr;
void register_platform(Platform* p) { g_platform = p; }
}  // namespace detail

Platform& platform() {
    if (!detail::g_platform) {
        std::abort();  // Backend failed to register before use.
    }
    return *detail::g_platform;
}

}  // namespace pancakes
