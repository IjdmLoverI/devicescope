#pragma once

#include "core/decoder.h"

#include <span>
#include <vector>

namespace ds {

/// One point of a line. When many packets fall together, it covers all their values.
struct HistoryPoint {
    Micros at{0};
    double low = 0;
    double high = 0;
};

/// Values for the graph with a fixed memory limit: the latest packets one by one and, for a
/// longer time, the lowest and the highest value of every tenth of a second. A short spike
/// therefore never disappears from the graph.
class History {
public:
    static constexpr std::size_t kSamples = 60'000;
    static constexpr std::size_t kSlots = 36'000;
    static constexpr Micros kSlot = std::chrono::milliseconds(100);

    explicit History(std::size_t fields, std::size_t samples = kSamples,
                     std::size_t slots = kSlots);

    /// Times must not go back; an earlier time is taken as the latest one.
    void add(Micros at, std::span<const double> values);

    /// At most about `columns` points of one field between two times. One more point on each side
    /// is included when there is one, so that a line can leave the edges.
    [[nodiscard]] std::vector<HistoryPoint> read(std::size_t field, Micros from, Micros to,
                                                 std::size_t columns) const;

    [[nodiscard]] std::size_t sampleCount() const noexcept { return m_samples.size; }
    [[nodiscard]] std::size_t slotCount() const noexcept { return m_slots.size; }

private:
    /// A table with a limit of rows; a new row takes the place of the oldest one.
    struct Ring {
        std::size_t capacity;
        std::size_t width;
        std::size_t head = 0;
        std::size_t size = 0;
        std::vector<Micros> times;
        std::vector<double> cells;

        [[nodiscard]] std::size_t row(std::size_t index) const noexcept {
            return (head + index) % capacity;
        }
        [[nodiscard]] Micros time(std::size_t index) const noexcept { return times[row(index)]; }
        std::span<double> append(Micros at);
        [[nodiscard]] std::span<double> last();
        [[nodiscard]] double cell(std::size_t index, std::size_t column) const noexcept {
            return cells[row(index) * width + column];
        }
        [[nodiscard]] std::size_t firstNotBefore(Micros at) const noexcept;
    };

    std::size_t m_fields;
    Ring m_samples;
    /// Two cells for a field: the lowest and the highest value.
    Ring m_slots;
    /// Used by add(); a member to avoid allocations.
    std::vector<double> m_clean;
};

} // namespace ds
