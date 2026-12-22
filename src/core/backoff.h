#pragma once

#include <algorithm>
#include <chrono>

namespace ds {

/// Growing pauses between attempts to connect.
class Backoff {
public:
    using Millis = std::chrono::milliseconds;

    explicit Backoff(Millis first = Millis(500), Millis longest = Millis(15'000))
        : m_first(first), m_longest(longest), m_next(first) {}

    /// The pause before the next attempt.
    Millis next() {
        const Millis pause = m_next;
        m_next = std::min(m_next * 2, m_longest);
        ++m_attempts;
        return pause;
    }
    /// Call when data arrives. An accepted connection alone is not enough: a peer that accepts
    /// and closes at once would otherwise be called without a pause.
    void reset() {
        m_next = m_first;
        m_attempts = 0;
    }
    [[nodiscard]] int attempts() const { return m_attempts; }

private:
    Millis m_first;
    Millis m_longest;
    Millis m_next;
    int m_attempts = 0;
};

} // namespace ds
