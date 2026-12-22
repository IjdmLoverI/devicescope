#include "core/stream_parser.h"

#include <algorithm>
#include <stdexcept>

namespace ds {

StreamParser::StreamParser(PacketFormat format) : m_format(std::move(format)) {
    if (m_format.start.empty() || m_format.fields.empty()) {
        throw std::invalid_argument("A packet needs start bytes and fields");
    }
}

void StreamParser::feed(ByteView bytes, PacketSink& sink) {
    m_buffer.insert(m_buffer.end(), bytes.begin(), bytes.end());
    process(sink, false);
}

void StreamParser::flush(PacketSink& sink) {
    process(sink, true);
}

ByteView StreamParser::view(std::size_t begin, std::size_t end) const {
    return ByteView(m_buffer).subspan(begin, end - begin);
}

/// Returns the buffer size when there is no start. Without `final` a start that is cut by the
/// end of the buffer counts too: its other bytes may come with the next piece.
std::size_t StreamParser::findStart(std::size_t from, bool final) const {
    const Bytes& start = m_format.start;
    const auto begin = m_buffer.begin() + static_cast<std::ptrdiff_t>(from);
    const auto found = std::search(begin, m_buffer.end(), start.begin(), start.end());
    if (found != m_buffer.end() || final) {
        return static_cast<std::size_t>(found - m_buffer.begin());
    }
    const std::size_t available = m_buffer.size() - from;
    for (std::size_t length = std::min(start.size() - 1, available); length > 0; --length) {
        if (std::equal(m_buffer.end() - static_cast<std::ptrdiff_t>(length), m_buffer.end(),
                       start.begin())) {
            return m_buffer.size() - length;
        }
    }
    return m_buffer.size();
}

StreamParser::Check StreamParser::check(std::size_t at, bool final) const {
    const std::size_t available = m_buffer.size() - at;
    const Check needMore =
        final ? Check{Verdict::Broken, m_buffer.size(), BrokenReason::Incomplete} : Check{};
    const std::size_t header = m_format.headerSize();
    if (available < header) {
        return needMore;
    }
    std::size_t payload = m_format.fieldsSize();
    if (m_format.length) {
        const std::uint64_t number =
            readUnsigned(view(at + m_format.start.size(), at + header), m_format.order);
        const std::size_t outside =
            m_format.length->counts == LengthCounts::Packet ? m_format.packetSize(0) : 0;
        if (number < payload + outside || number > m_format.length->maxPayload + outside) {
            return {Verdict::Broken, at + header, BrokenReason::Length};
        }
        payload = static_cast<std::size_t>(number) - outside;
    }
    const std::size_t total = m_format.packetSize(payload);
    if (available < total) {
        return needMore;
    }
    const std::size_t sumAt = at + header + payload;
    std::size_t from = at;
    if (m_format.checksum.from == ChecksumFrom::Length) {
        from += m_format.start.size();
    } else if (m_format.checksum.from == ChecksumFrom::Payload) {
        from += header;
    }
    const std::uint64_t expected = readUnsigned(view(sumAt, at + total), m_format.checksum.order);
    if (checksum(m_format.checksum.kind, view(from, sumAt)) != expected) {
        return {Verdict::Broken, at + total, BrokenReason::Checksum};
    }
    return {Verdict::Good, at + total};
}

void StreamParser::process(PacketSink& sink, bool final) {
    std::size_t reported = 0;
    for (;;) {
        const std::size_t at = findStart(m_scan, final);
        if (m_broken && at >= m_broken->end) {
            // Nothing useful inside the broken packet: report it whole and go on after it.
            sink.onBroken(view(m_broken->begin, m_broken->end), m_broken->reason);
            reported = m_broken->end;
            m_scan = m_broken->end;
            m_broken.reset();
            continue;
        }
        if (!m_broken && at > reported) {
            sink.onLoose(view(reported, at));
            reported = at;
        }
        m_scan = at;
        if (at == m_buffer.size()) {
            break;
        }
        const Check result = check(at, final);
        if (result.verdict == Verdict::NeedMore) {
            break;
        }
        if (result.verdict == Verdict::Good) {
            if (m_broken) {
                sink.onBroken(view(m_broken->begin, at), m_broken->reason);
                m_broken.reset();
            }
            sink.onPacket(view(at, result.end),
                          view(at + m_format.headerSize(),
                               result.end - checksumSize(m_format.checksum.kind)));
            reported = result.end;
            m_scan = result.end;
            continue;
        }
        // A start inside a packet that is already broken is not one more broken packet.
        if (!m_broken) {
            m_broken = BrokenRange{at, result.end, result.reason};
        }
        m_scan = at + 1;
    }
    discard(reported);
}

void StreamParser::discard(std::size_t count) {
    m_buffer.erase(m_buffer.begin(), m_buffer.begin() + static_cast<std::ptrdiff_t>(count));
    m_scan -= count;
    if (m_broken) {
        m_broken->begin -= count;
        m_broken->end -= count;
    }
}

} // namespace ds
