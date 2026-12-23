#include "core/session_clock.h"

#ifdef __linux__
#include <ctime>
#endif

namespace ds {

std::chrono::nanoseconds sessionClock() noexcept {
#ifdef __linux__
    timespec now{};
    if (clock_gettime(CLOCK_BOOTTIME, &now) == 0) {
        return std::chrono::seconds(now.tv_sec) + std::chrono::nanoseconds(now.tv_nsec);
    }
#endif
    return std::chrono::steady_clock::now().time_since_epoch();
}

} // namespace ds
