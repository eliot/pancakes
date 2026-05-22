// Internal-only: backends use this to register themselves with the common
// platform() accessor.
#pragma once

namespace pancakes {
class Platform;
namespace detail {
void register_platform(Platform* p);
}
}  // namespace pancakes
