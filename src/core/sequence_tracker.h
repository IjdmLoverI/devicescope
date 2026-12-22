#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>

namespace ds {

/// Counts lost packets by the packet number.
///
/// The number wraps around at the size of its type. A small step forward means lost packets.
/// A step back or a very large one means that the device started again or a packet came twice or
/// out of order: such steps are counted apart, because a loss cannot be told from them.
class SequenceTracker {
public:
    explicit SequenceTracker(std::size_t bytes) noexcept;

    /// Returns the number of packets missing right before this one.
    std::uint64_t next(std::uint64_t number) noexcept;
    /// Call after a reconnect: the gap is unknown and is not a loss on the line.
    void reset() noexcept { m_expected.reset(); }

    [[nodiscard]] std::uint64_t lost() const noexcept { return m_lost; }
    [[nodiscard]] std::uint64_t jumps() const noexcept { return m_jumps; }

private:
    std::uint64_t m_mask;
    std::uint64_t m_largestGap;
    std::optional<std::uint64_t> m_expected;
    std::uint64_t m_lost = 0;
    std::uint64_t m_jumps = 0;
};

} // namespace ds
