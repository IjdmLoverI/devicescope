#include "core/sequence_tracker.h"

namespace ds {

namespace {
/// With a two byte number and more, a gap above this is taken for a restart of the device.
constexpr std::uint64_t kLargestGap = 10'000;
} // namespace

SequenceTracker::SequenceTracker(std::size_t bytes) noexcept
    : m_mask(bytes >= 8 ? ~std::uint64_t{0} : (std::uint64_t{1} << (8 * bytes)) - 1),
      m_largestGap(bytes == 1 ? 127 : kLargestGap) {}

std::uint64_t SequenceTracker::next(std::uint64_t number) noexcept {
    number &= m_mask;
    std::uint64_t missing = 0;
    if (m_expected) {
        const std::uint64_t gap = (number - *m_expected) & m_mask;
        if (gap > m_largestGap) {
            ++m_jumps;
        } else {
            missing = gap;
            m_lost += gap;
        }
    }
    m_expected = (number + 1) & m_mask;
    return missing;
}

} // namespace ds
