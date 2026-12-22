#pragma once

#include <cstddef>
#include <cstdint>
#include <deque>
#include <optional>

namespace ds {

/// Counts lost packets by the packet number.
///
/// The number wraps around at the size of its type. A small step forward means missing packets.
/// UDP may swap neighbours: a missing packet that still arrives is taken off the loss again. Any
/// other step back is a repeated packet or a device that started again; both are "jumps" and do
/// not add to the loss. Only a restart near the top of the numbers looks like a gap: from 200 to 0
/// in one byte counts as 55 lost packets, and nothing in the numbers tells the two cases apart.
class SequenceTracker {
public:
    explicit SequenceTracker(std::size_t bytes) noexcept;

    void next(std::uint64_t number);
    /// Call after a reconnect: the gap is unknown and is not a loss on the line.
    void reset();

    [[nodiscard]] std::uint64_t lost() const noexcept { return m_lost; }
    [[nodiscard]] std::uint64_t jumps() const noexcept { return m_jumps; }

private:
    /// Only the latest missing numbers are remembered; an older one stays a loss.
    static constexpr std::size_t kRemembered = 64;

    void startAt(std::uint64_t number);
    [[nodiscard]] bool wasMissing(std::uint64_t number);

    std::uint64_t m_mask;
    std::uint64_t m_largestGap;
    std::optional<std::uint64_t> m_expected;
    /// After a step back: the number that proves that the device counts from there.
    std::optional<std::uint64_t> m_restartProof;
    std::deque<std::uint64_t> m_missing;
    std::uint64_t m_lost = 0;
    std::uint64_t m_jumps = 0;
};

} // namespace ds
