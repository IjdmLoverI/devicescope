#include "core/live_store.h"

#include <algorithm>
#include <cmath>

namespace ds {

LiveStore::LiveStore(PacketFormat format, std::int64_t wallStartMs, SessionClock clock)
    : m_format(std::move(format)), m_wallStartMs(wallStartMs), m_clock(clock),
      m_history(m_format.fields.size()) {
    m_status.fields.resize(m_format.fields.size());
}

Micros LiveStore::nowLocked() const {
    if (m_recordedTime) {
        return *m_recordedTime;
    }
    return m_stoppedAt ? *m_stoppedAt : std::chrono::duration_cast<Micros>(m_clock() - m_start);
}

Micros LiveStore::now() const {
    const std::scoped_lock lock(m_mutex);
    return nowLocked();
}

void LiveStore::setRecordedTime(Micros now) {
    const std::scoped_lock lock(m_mutex);
    m_recordedTime = now;
}

void LiveStore::apply(const DecodedBatch& batch, const Counters& counters) {
    const std::size_t width = m_format.fields.size();
    const std::scoped_lock lock(m_mutex);

    const std::int64_t index = nowLocked() / kRateSlot;
    RateSlot& slot = m_rates[static_cast<std::size_t>(index) % kRateSlots];
    if (slot.index != index) {
        slot = {index, 0, 0};
    }
    slot.packets += counters.good - m_status.counters.good;
    slot.bytes += counters.bytesIn - m_status.counters.bytesIn;
    m_status.counters = counters;

    for (std::size_t i = 0; i < batch.times.size(); ++i) {
        const auto values = std::span(batch.values).subspan(i * width, width);
        m_history.add(batch.times[i], values);
        for (std::size_t j = 0; j < width; ++j) {
            FieldState& field = m_status.fields[j];
            const double value = values[j];
            field.value = value;
            if (!std::isfinite(value)) { // one 1/0 must not spoil the range for the whole session
                continue;
            }
            field.lowest = field.known ? std::fmin(field.lowest, value) : value;
            field.highest = field.known ? std::fmax(field.highest, value) : value;
            field.value = value;
            field.known = true;
        }
    }
    for (const LimitChange& change : batch.limits) {
        m_status.fields[change.field].limit = change.state;
    }

    // Entries that would leave at once are only counted.
    const std::size_t skip = batch.log.size() > kLogEntries ? batch.log.size() - kLogEntries : 0;
    m_logCount += batch.log.size();
    for (const LogEntry& entry : std::span(batch.log).subspan(skip)) {
        const ByteView kept = ByteView(entry.bytes).first(std::min(entry.bytes.size(), kLogBytes));
        m_log.push_back(
            {entry.at, entry.kind, entry.reason, Bytes(kept.begin(), kept.end()), entry.fullSize});
    }
    while (m_log.size() > kLogEntries) {
        m_log.pop_front();
    }
}

void LiveStore::addEvent(Event event) {
    const std::scoped_lock lock(m_mutex);
    m_events.push_back(std::move(event));
    ++m_eventCount;
    if (m_events.size() > kEvents) {
        m_events.pop_front();
    }
}

void LiveStore::setCommand(const CommandRecord& record) {
    const std::scoped_lock lock(m_mutex);
    if (m_commandsClosed) {
        return;
    }
    const auto found = std::ranges::find(m_commands, record.id, &CommandRecord::id);
    if (found != m_commands.end()) {
        *found = record;
        return;
    }
    m_commands.push_back(record);
    if (m_commands.size() > kCommands) {
        m_commands.pop_front();
    }
}

void LiveStore::closeCommands(const Message& reason) {
    const std::scoped_lock lock(m_mutex);
    m_commandsClosed = true;
    for (CommandRecord& record : m_commands) {
        if (record.state == CommandState::Queued || record.state == CommandState::Sending ||
            record.state == CommandState::Waiting) {
            record.state = CommandState::Failed;
            record.detail = reason;
        }
    }
}

std::vector<CommandRecord> LiveStore::commands() const {
    const std::scoped_lock lock(m_mutex);
    return {m_commands.begin(), m_commands.end()};
}

void LiveStore::setState(LinkState state, Message detail, int attempt,
                         std::chrono::milliseconds untilRetry) {
    const std::scoped_lock lock(m_mutex);
    if (state == LinkState::Stopped && !m_stoppedAt) { // the worker reports the stop once more
        m_stoppedAt = nowLocked();
    }
    m_status.state = state;
    m_status.detail = std::move(detail);
    m_status.attempt = attempt;
    m_retryAt = Clock::now() + untilRetry;
}

LiveStatus LiveStore::status() const {
    const std::scoped_lock lock(m_mutex);
    LiveStatus result = m_status;
    if (result.state == LinkState::Waiting) {
        result.untilRetry = std::max(
            std::chrono::milliseconds(0),
            std::chrono::duration_cast<std::chrono::milliseconds>(m_retryAt - Clock::now()));
    }
    if (result.state == LinkState::Stopped) { // its clock stands still and would keep the last rate
        result.packetsPerSecond = 0;
        result.bytesPerSecond = 0;
        return result;
    }
    // Only whole slots: the current one is still filling and would show too little.
    const std::int64_t current = nowLocked() / kRateSlot;
    std::uint64_t packets = 0;
    std::uint64_t bytes = 0;
    for (const RateSlot& slot : m_rates) {
        if (slot.index >= 0 && slot.index < current &&
            slot.index >= current - static_cast<std::int64_t>(kRateSlots - 1)) {
            packets += slot.packets;
            bytes += slot.bytes;
        }
    }
    const auto slots = std::clamp<std::int64_t>(current, 1, kRateSlots - 1);
    const double seconds =
        std::chrono::duration<double>(kRateSlot).count() * static_cast<double>(slots);
    result.packetsPerSecond = static_cast<double>(packets) / seconds;
    result.bytesPerSecond = static_cast<double>(bytes) / seconds;
    return result;
}

std::vector<HistoryPoint> LiveStore::history(std::size_t field, Micros from, Micros to,
                                             std::size_t columns) const {
    const std::scoped_lock lock(m_mutex);
    return m_history.read(field, from, to, columns);
}

std::vector<NumberedLogEntry> LiveStore::logAfter(std::uint64_t after, std::size_t limit) const {
    const std::scoped_lock lock(m_mutex);
    std::vector<NumberedLogEntry> result;
    if (after >= m_logCount) {
        return result;
    }
    const std::size_t wanted =
        std::min({static_cast<std::size_t>(m_logCount - after), m_log.size(), limit});
    result.reserve(wanted);
    for (std::size_t i = m_log.size() - wanted; i < m_log.size(); ++i) {
        result.push_back({m_logCount - m_log.size() + i + 1, m_log[i]});
    }
    return result;
}

std::vector<NumberedEvent> LiveStore::eventsAfter(std::uint64_t after) const {
    const std::scoped_lock lock(m_mutex);
    std::vector<NumberedEvent> result;
    const std::uint64_t first = m_eventCount - m_events.size();
    for (std::size_t i = 0; i < m_events.size(); ++i) {
        if (first + i + 1 > after) {
            result.push_back({first + i + 1, m_events[i]});
        }
    }
    return result;
}

} // namespace ds
