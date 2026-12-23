#pragma once

#include "core/sequence_tracker.h"
#include "core/stream_parser.h"

#include <chrono>
#include <optional>
#include <vector>

namespace ds {

/// Time since the start of a session, from a steady clock.
using Micros = std::chrono::microseconds;

struct Counters {
    std::uint64_t good = 0;
    std::uint64_t broken = 0;
    std::uint64_t lost = 0;
    std::uint64_t jumps = 0;
    std::uint64_t looseBytes = 0;
    std::uint64_t bytesIn = 0;
    std::uint64_t bytesOut = 0;
};

enum class LogKind { Packet, Broken, Loose, Sent };

struct LogEntry {
    Micros at{0};
    LogKind kind = LogKind::Packet;
    /// Why a packet is broken.
    BrokenReason reason = BrokenReason::Checksum;
    Bytes bytes;
    /// Larger than `bytes` when the entry was cut for the screen, see LiveStore.
    std::size_t fullSize = 0;
};

enum class LimitState { Normal, Below, Above };

struct LimitChange {
    Micros at{0};
    std::size_t field = 0;
    LimitState state = LimitState::Normal;
    double value = 0;
};

/// What came out of one piece of data. The object is reused to avoid allocations.
struct DecodedBatch {
    std::vector<Micros> times;
    /// Values of all packets in a row: fields of the first packet, fields of the second...
    std::vector<double> values;
    std::vector<LogEntry> log;
    std::vector<LimitChange> limits;

    void clear();
};

/// Turns received bytes into values. The live view, the replay and the export all use it, so the
/// same bytes with the same times always give the same result.
class Decoder {
public:
    /// After this much silence the parser stops waiting for the rest of a packet.
    static constexpr Micros kQuiet = std::chrono::milliseconds(250);

    explicit Decoder(const PacketFormat& format);

    void feed(Micros at, ByteView bytes, DecodedBatch& out);
    /// Call from time to time while nothing arrives.
    void idle(Micros now, DecodedBatch& out);
    /// The connection was closed: whatever is unfinished stays unfinished.
    void restart(Micros at, DecodedBatch& out);
    void sent(Micros at, ByteView bytes, DecodedBatch& out);

    [[nodiscard]] const Counters& counters() const noexcept { return m_counters; }
    [[nodiscard]] const PacketFormat& format() const noexcept { return m_parser.format(); }

private:
    class Output;

    void flush(Micros at, DecodedBatch& out);
    void checkLimit(std::size_t field, double value, Micros at, DecodedBatch& out);

    StreamParser m_parser;
    std::optional<std::size_t> m_number;
    SequenceTracker m_tracker;
    std::vector<LimitState> m_limits;
    /// The smallest and the largest value of every field, see checkLimit().
    std::vector<double> m_lowest;
    std::vector<double> m_highest;
    /// Since when a value that had left its limits is inside again.
    std::vector<std::optional<Micros>> m_insideSince;
    Counters m_counters;
    Micros m_lastAt{0};
};

} // namespace ds
