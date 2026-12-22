#include "core/history.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace ds {

std::span<double> History::Ring::append(Micros at) {
    std::size_t place = 0;
    if (size < capacity) {
        place = size++;
        times.push_back(at);
        cells.resize(cells.size() + width);
    } else {
        place = head;
        head = head + 1 == capacity ? 0 : head + 1;
        times[place] = at;
    }
    return std::span(cells).subspan(place * width, width);
}

std::span<double> History::Ring::last() {
    return std::span(cells).subspan(row(size - 1) * width, width);
}

std::size_t History::Ring::firstNotBefore(Micros at) const noexcept {
    std::size_t low = 0;
    std::size_t high = size;
    while (low < high) {
        const std::size_t middle = (low + high) / 2;
        if (time(middle) < at) {
            low = middle + 1;
        } else {
            high = middle;
        }
    }
    return low;
}

History::History(std::size_t fields, std::size_t samples, std::size_t slots)
    : m_fields(fields),
      m_samples{
          .capacity = std::max<std::size_t>(samples, 1), .width = fields, .times = {}, .cells = {}},
      m_slots{.capacity = std::max<std::size_t>(slots, 1),
              .width = 2 * fields,
              .times = {},
              .cells = {}} {}

void History::add(Micros at, std::span<const double> values) {
    if (m_samples.size > 0) {
        at = std::max(at, m_samples.time(m_samples.size - 1));
    }
    // An infinite value has no place on a scale. As "not a number" it leaves the values around it,
    // and the lowest and the highest of its slot, as they are.
    m_clean.assign(values.begin(), values.end());
    for (double& value : m_clean) {
        value = std::isfinite(value) ? value : std::numeric_limits<double>::quiet_NaN();
    }
    std::ranges::copy(m_clean, m_samples.append(at).begin());

    const Micros slot = at - at % kSlot;
    const bool fresh = m_slots.size == 0 || m_slots.time(m_slots.size - 1) != slot;
    const std::span<double> cells = fresh ? m_slots.append(slot) : m_slots.last();
    for (std::size_t i = 0; i < m_fields; ++i) {
        // fmin and fmax skip "not a number" when the other value is good.
        cells[2 * i] = fresh ? m_clean[i] : std::fmin(cells[2 * i], m_clean[i]);
        cells[2 * i + 1] = fresh ? m_clean[i] : std::fmax(cells[2 * i + 1], m_clean[i]);
    }
}

std::vector<HistoryPoint> History::read(std::size_t field, Micros from, Micros to,
                                        std::size_t columns) const {
    std::vector<HistoryPoint> points;
    if (m_samples.size == 0 || to < from || columns == 0) {
        return points;
    }
    // Single packets when they reach back far enough, otherwise the slots.
    const bool useSamples =
        m_samples.time(0) <= from || m_samples.size < m_samples.capacity || m_slots.size == 0;
    const Ring& ring = useSamples ? m_samples : m_slots;
    const std::size_t lowColumn = useSamples ? field : 2 * field;
    const std::size_t highColumn = useSamples ? field : 2 * field + 1;

    std::size_t begin = ring.firstNotBefore(from);
    std::size_t end = ring.firstNotBefore(to + Micros(1));
    begin -= begin > 0 ? 1 : 0;
    end += end < ring.size ? 1 : 0;

    const std::size_t count = end - begin;
    const Micros step =
        count > columns ? (to - from) / static_cast<Micros::rep>(columns) : Micros(0);
    for (std::size_t i = begin; i < end; ++i) {
        const Micros at = ring.time(i);
        const double low = ring.cell(i, lowColumn);
        const double high = ring.cell(i, highColumn);
        if (std::isnan(low) && std::isnan(high)) {
            continue;
        }
        // Columns are counted from zero time, so they do not shimmer while the graph moves.
        const bool sameColumn =
            step.count() > 0 && !points.empty() && at / step == points.back().at / step;
        if (sameColumn) {
            points.back().low = std::fmin(points.back().low, low);
            points.back().high = std::fmax(points.back().high, high);
        } else {
            points.push_back({at, low, high});
        }
    }
    return points;
}

} // namespace ds
