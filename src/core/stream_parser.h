#pragma once

#include "core/packet_format.h"

#include <optional>

namespace ds {

enum class BrokenReason {
    /// The checksum does not match.
    Checksum,
    /// The length field is smaller than the fields or larger than allowed.
    Length,
    /// The rest of the packet never came.
    Incomplete,
};

class PacketSink {
public:
    PacketSink() = default;
    PacketSink(const PacketSink&) = delete;
    PacketSink& operator=(const PacketSink&) = delete;
    PacketSink(PacketSink&&) = delete;
    PacketSink& operator=(PacketSink&&) = delete;
    virtual ~PacketSink() = default;

    // The views are valid only during the call.
    virtual void onPacket(ByteView packet, ByteView payload) = 0;
    virtual void onBroken(ByteView bytes, BrokenReason reason) = 0;
    /// Bytes that belong to no packet: noise, text, the end of something cut.
    virtual void onLoose(ByteView bytes) = 0;
};

/// Finds packets in a stream that arrives in pieces of any size.
///
/// Every byte given to feed() is reported exactly once and in order: as a part of a packet, of a
/// broken packet or as a loose byte. After a broken packet the search starts again one byte
/// after its start, so a good packet hidden inside the broken length is still found.
/// Between calls the parser holds back less than two packets of the maximum size.
class StreamParser {
public:
    /// Throws std::invalid_argument for a format without start bytes or fields. The loader never
    /// makes such a format.
    explicit StreamParser(PacketFormat format);

    void feed(ByteView bytes, PacketSink& sink);
    /// The stream went quiet or ended: nothing more will complete what is waiting.
    void flush(PacketSink& sink);
    [[nodiscard]] std::size_t pending() const noexcept { return m_buffer.size(); }
    [[nodiscard]] const PacketFormat& format() const noexcept { return m_format; }

private:
    enum class Verdict { Good, Broken, NeedMore };
    struct Check {
        Verdict verdict = Verdict::NeedMore;
        std::size_t end = 0;
        BrokenReason reason = BrokenReason::Checksum;
    };
    struct BrokenRange {
        std::size_t begin = 0;
        std::size_t end = 0;
        BrokenReason reason = BrokenReason::Checksum;
    };

    void process(PacketSink& sink, bool final);
    [[nodiscard]] std::size_t findStart(std::size_t from, bool final) const;
    [[nodiscard]] Check check(std::size_t at, bool final) const;
    [[nodiscard]] ByteView view(std::size_t begin, std::size_t end) const;
    void discard(std::size_t count);

    PacketFormat m_format;
    Bytes m_buffer;
    /// The next place to look for a packet; bytes before it are held only for `m_broken`.
    std::size_t m_scan = 0;
    std::optional<BrokenRange> m_broken;
};

} // namespace ds
