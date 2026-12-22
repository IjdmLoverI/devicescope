#pragma once

#include "core/command.h"
#include "core/history.h"
#include "core/session_clock.h"

#include <array>
#include <deque>
#include <mutex>

namespace ds {

enum class LinkState {
    Stopped,
    Connecting,
    Connected,
    /// Connected, but nothing has arrived for longer than the limit.
    Silent,
    /// Waiting before the next attempt.
    Waiting,
    /// A recorded session was played to the end.
    Ended,
};

enum class EventKind { Link, Limit, LimitEnd, Command, Recording };

struct Event {
    Micros at{0};
    /// Milliseconds since 1970, only to show to people.
    std::int64_t wallMs = 0;
    EventKind kind = EventKind::Link;
    Message message;
};

struct FieldState {
    bool known = false;
    double value = 0;
    double lowest = 0;
    double highest = 0;
    LimitState limit = LimitState::Normal;
};

struct LiveStatus {
    LinkState state = LinkState::Stopped;
    /// Why the link is in this state, for example the last error.
    Message detail;
    int attempt = 0;
    std::chrono::milliseconds untilRetry{0};
    Counters counters;
    double packetsPerSecond = 0;
    double bytesPerSecond = 0;
    std::vector<FieldState> fields;
};

struct NumberedLogEntry {
    std::uint64_t number = 0;
    LogEntry entry;
};

struct NumberedEvent {
    std::uint64_t number = 0;
    Event event;
};

/// Everything the window and the web page show about one session. The receiving thread writes, any
/// thread may read a copy. All parts have a size limit.
class LiveStore {
public:
    using Clock = std::chrono::steady_clock;
    static constexpr std::size_t kLogEntries = 20'000;
    /// Only the first bytes of a very long entry are kept.
    static constexpr std::size_t kLogBytes = 256;
    static constexpr std::size_t kEvents = 2'000;
    static constexpr std::size_t kCommands = 200;

    LiveStore(PacketFormat format, std::int64_t wallStartMs, SessionClock clock = &sessionClock);

    [[nodiscard]] const PacketFormat& format() const noexcept { return m_format; }

    /// Time for people. It is the wall time of the start plus the steady time since then, so it
    /// does not jump when somebody sets the clock.
    [[nodiscard]] std::int64_t wallMsAt(Micros at) const noexcept {
        return m_wallStartMs + std::chrono::duration_cast<std::chrono::milliseconds>(at).count();
    }

    // For the receiving thread.
    void apply(const DecodedBatch& batch, const Counters& counters);
    void addEvent(Event event);
    /// Adds a command or replaces its earlier state.
    void setCommand(const CommandRecord& record);
    /// The session is over: commands without an answer end with this reason, and nothing changes
    /// them any more.
    void closeCommands(const Message& reason);
    void setState(LinkState state, Message detail = {}, int attempt = 0,
                  std::chrono::milliseconds untilRetry = std::chrono::milliseconds(0));
    /// A replay runs on the clock of the recording, not on ours.
    void setRecordedTime(Micros now);

    // For readers.
    [[nodiscard]] LiveStatus status() const;
    /// The current time of the session: the right edge of the graph.
    [[nodiscard]] Micros now() const;
    [[nodiscard]] std::vector<HistoryPoint> history(std::size_t field, Micros from, Micros to,
                                                    std::size_t columns) const;
    /// Entries with a number above `after`, the latest `limit` of them.
    [[nodiscard]] std::vector<NumberedLogEntry> logAfter(std::uint64_t after,
                                                         std::size_t limit) const;
    [[nodiscard]] std::vector<NumberedEvent> eventsAfter(std::uint64_t after) const;
    [[nodiscard]] std::vector<CommandRecord> commands() const;

private:
    struct RateSlot {
        std::int64_t index = -1;
        std::uint64_t packets = 0;
        std::uint64_t bytes = 0;
    };
    static constexpr std::size_t kRateSlots = 11;
    static constexpr Micros kRateSlot = std::chrono::milliseconds(200);

    [[nodiscard]] Micros nowLocked() const;

    const PacketFormat m_format;
    const std::int64_t m_wallStartMs;
    const SessionClock m_clock;
    const std::chrono::nanoseconds m_start = m_clock();

    mutable std::mutex m_mutex;
    History m_history;
    LiveStatus m_status;
    Clock::time_point m_retryAt;
    std::optional<Micros> m_recordedTime;
    /// The session is over and its clock stands still, so the graph stays where it was.
    std::optional<Micros> m_stoppedAt;
    std::array<RateSlot, kRateSlots> m_rates{};
    std::deque<LogEntry> m_log;
    std::uint64_t m_logCount = 0;
    std::deque<Event> m_events;
    std::uint64_t m_eventCount = 0;
    std::deque<CommandRecord> m_commands;
    bool m_commandsClosed = false;
};

} // namespace ds
