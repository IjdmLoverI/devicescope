#include "core/decoder.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace ds {

namespace {

/// A value that trembles at its limit must not give an event with every packet: it has to come
/// back inside by this part of the range...
constexpr double kReturnPart = 0.02;
/// ...or to stay inside for this long. An error code that returns to zero never goes below it.
constexpr Micros kReturnTime = std::chrono::seconds(5);

LogEntry logEntry(Micros at, LogKind kind, ByteView bytes,
                  BrokenReason reason = BrokenReason::Checksum) {
    return {at, kind, reason, Bytes(bytes.begin(), bytes.end()), bytes.size()};
}

/// `span` is the difference between the largest and the smallest value so far.
double returnMargin(const Field& field, double span) {
    if (field.min && field.max) {
        return (*field.max - *field.min) * kReturnPart;
    }
    // With one limit there is no range, and two percent of a limit of zero is nothing. So the
    // value has to come back by a little more than the last digit on the screen as well.
    const double limit = std::abs(field.min.value_or(field.max.value_or(0)));
    const double digit = 1.5 * std::pow(10.0, -field.decimals);
    return std::max({limit * kReturnPart, span * kReturnPart, digit});
}

} // namespace

void DecodedBatch::clear() {
    times.clear();
    values.clear();
    log.clear();
    limits.clear();
}

class Decoder::Output final : public PacketSink {
public:
    Output(Decoder& decoder, Micros at, DecodedBatch& out)
        : m_decoder(decoder), m_at(at), m_out(out) {}

    void onPacket(ByteView packet, ByteView payload) override {
        ++m_decoder.m_counters.good;
        m_out.log.push_back(logEntry(m_at, LogKind::Packet, packet));
        m_out.times.push_back(m_at);
        const PacketFormat& format = m_decoder.format();
        for (std::size_t i = 0; i < format.fields.size(); ++i) {
            const double value = readField(format, format.fields[i], payload);
            m_out.values.push_back(value);
            m_decoder.checkLimit(i, value, m_at, m_out);
        }
        if (m_decoder.m_number) {
            m_decoder.m_tracker.next(
                readFieldBits(format, format.fields[*m_decoder.m_number], payload));
            m_decoder.m_counters.lost = m_decoder.m_tracker.lost();
            m_decoder.m_counters.jumps = m_decoder.m_tracker.jumps();
        }
    }

    void onBroken(ByteView bytes, BrokenReason reason) override {
        ++m_decoder.m_counters.broken;
        m_out.log.push_back(logEntry(m_at, LogKind::Broken, bytes, reason));
    }

    void onLoose(ByteView bytes) override {
        m_decoder.m_counters.looseBytes += bytes.size();
        m_out.log.push_back(logEntry(m_at, LogKind::Loose, bytes));
    }

private:
    Decoder& m_decoder;
    Micros m_at;
    DecodedBatch& m_out;
};

Decoder::Decoder(const PacketFormat& format)
    : m_parser(format), m_number(format.sequenceIndex()),
      m_tracker(m_number ? fieldSize(format.fields[*m_number].type) : 1),
      m_limits(format.fields.size(), LimitState::Normal),
      m_lowest(format.fields.size(), std::numeric_limits<double>::infinity()),
      m_highest(format.fields.size(), -std::numeric_limits<double>::infinity()),
      m_insideSince(format.fields.size()) {}

void Decoder::feed(Micros at, ByteView bytes, DecodedBatch& out) {
    idle(at, out);
    m_lastAt = at;
    m_counters.bytesIn += bytes.size();
    Output output(*this, at, out);
    m_parser.feed(bytes, output);
}

void Decoder::idle(Micros now, DecodedBatch& out) {
    if (m_parser.pending() > 0 && now - m_lastAt >= kQuiet) {
        flush(m_lastAt + kQuiet, out);
    }
}

void Decoder::restart(Micros at, DecodedBatch& out) {
    idle(at, out); // a long quiet time before the end gives the same times as in the live view
    flush(at, out);
    m_tracker.reset();
}

void Decoder::sent(Micros at, ByteView bytes, DecodedBatch& out) {
    m_counters.bytesOut += bytes.size();
    out.log.push_back(logEntry(at, LogKind::Sent, bytes));
}

void Decoder::flush(Micros at, DecodedBatch& out) {
    Output output(*this, at, out);
    m_parser.flush(output);
}

void Decoder::checkLimit(std::size_t index, double value, Micros at, DecodedBatch& out) {
    const Field& field = format().fields[index];
    if ((!field.min && !field.max) || std::isnan(value)) {
        return;
    }
    LimitState& state = m_limits[index];
    if (std::isfinite(value)) {
        m_lowest[index] = std::fmin(m_lowest[index], value);
        m_highest[index] = std::fmax(m_highest[index], value);
    }
    double margin = returnMargin(field, m_highest[index] - m_lowest[index]);
    std::optional<Micros>& insideSince = m_insideSince[index];
    const bool inside = (!field.min || value >= *field.min) && (!field.max || value <= *field.max);
    if (state == LimitState::Normal || !inside) {
        insideSince.reset();
    } else if (at - insideSince.value_or(at) >= kReturnTime) {
        margin = 0;
    } else {
        insideSince = insideSince.value_or(at);
    }
    const bool tooLow =
        field.min && value < *field.min + (state == LimitState::Below ? margin : 0.0);
    const bool tooHigh =
        field.max && value > *field.max - (state == LimitState::Above ? margin : 0.0);
    LimitState next = tooHigh ? LimitState::Above : LimitState::Normal;
    if (tooLow) {
        next = LimitState::Below;
    }
    if (next != state) {
        state = next;
        out.limits.push_back({at, index, next, value});
    }
}

} // namespace ds
