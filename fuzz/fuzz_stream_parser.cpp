// Any bytes cut in any places: every byte must come out exactly once and in order, and the
// parser must not hold more than two packets.
#include "core/stream_parser.h"

#include <cstdlib>

namespace {

constexpr std::string_view kFormat = R"({
  "name": "fuzz", "byteOrder": "little", "start": "AA 55",
  "length": { "type": "u8", "counts": "payload", "max": 32 },
  "fields": [ { "name": "a", "type": "u8" }, { "name": "b", "type": "i16" } ],
  "checksum": { "type": "sum8" }
})";

struct Collector final : ds::PacketSink {
    ds::Bytes all;
    void append(ds::ByteView bytes) { all.insert(all.end(), bytes.begin(), bytes.end()); }
    void onPacket(ds::ByteView packet, ds::ByteView) override { append(packet); }
    void onBroken(ds::ByteView bytes, ds::BrokenReason) override { append(bytes); }
    void onLoose(ds::ByteView bytes) override { append(bytes); }
};

} // namespace

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
    static const auto format = std::get<ds::PacketFormat>(ds::parsePacketFormat(kFormat));
    ds::StreamParser parser(format);
    Collector out;
    const ds::ByteView input(data, size);
    std::size_t at = 0;
    while (at < size) {
        // The data itself chooses the size of the next piece.
        const std::size_t piece = std::min<std::size_t>(1 + input[at] % 48U, size - at);
        parser.feed(input.subspan(at, piece), out);
        at += piece;
        if (parser.pending() >= 2 * format.maxPacketSize()) {
            std::abort();
        }
    }
    parser.flush(out);
    if (out.all != ds::Bytes(input.begin(), input.end()) || parser.pending() != 0) {
        std::abort();
    }
    return 0;
}
