#include "core/sequence_tracker.h"

#include <algorithm>

namespace ds {

namespace {
/// With a two byte number and more, a gap above this is taken for a restart of the device.
constexpr std::uint64_t kLargestGap = 10'000;
} // namespace

SequenceTracker::SequenceTracker(std::size_t bytes) noexcept
    : m_mask(bytes >= 8 ? ~std::uint64_t{0} : (std::uint64_t{1} << (8 * bytes)) - 1),
      m_largestGap(bytes == 1 ? 127 : kLargestGap) {}

void SequenceTracker::reset() {
    m_expected.reset();
    m_restartProof.reset();
    m_missing.clear();
}

void SequenceTracker::startAt(std::uint64_t number) {
    reset();
    m_expected = (number + 1) & m_mask;
}

bool SequenceTracker::wasMissing(std::uint64_t number) {
    const auto found = std::ranges::find(m_missing, number);
    if (found == m_missing.end()) {
        return false;
    }
    m_missing.erase(found);
    return true;
}

void SequenceTracker::next(std::uint64_t number) {
    number &= m_mask;
    if (!m_expected) {
        startAt(number);
        return;
    }
    const std::uint64_t gap = (number - *m_expected) & m_mask;
    if (gap <= m_largestGap) {
        std::erase(m_missing, number); // the numbers went around and this one is used again
        m_lost += gap;
        for (std::uint64_t i = gap - std::min<std::uint64_t>(gap, kRemembered); i < gap; ++i) {
            m_missing.push_back((*m_expected + i) & m_mask);
        }
        while (m_missing.size() > kRemembered) {
            m_missing.pop_front();
        }
        m_expected = (number + 1) & m_mask;
        m_restartProof.reset();
        return;
    }
    if (wasMissing(number)) {
        --m_lost; // it was only late
        return;
    }
    if (m_restartProof == number) {
        startAt(number); // the second packet in a row from the new place: the device counts there
        return;
    }
    ++m_jumps;
    const std::uint64_t back = (*m_expected - number) & m_mask;
    if (back <= m_largestGap) {
        m_restartProof = (number + 1) & m_mask; // perhaps only a repeated packet
    } else {
        startAt(number);
    }
}

} // namespace ds
