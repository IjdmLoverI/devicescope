#pragma once

#include <chrono>

namespace ds {

/// Time from a steady clock that also counts while the computer sleeps. The packets after a sleep
/// then get the right time, and the graph shows the gap.
///
/// std::chrono::steady_clock does this on Windows, but on Linux it stands still during a sleep.
[[nodiscard]] std::chrono::nanoseconds sessionClock() noexcept;

/// Tests put their own clock here.
using SessionClock = std::chrono::nanoseconds (*)();

} // namespace ds
