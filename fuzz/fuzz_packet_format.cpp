// Any text must give either a usable description or an error, never a crash.
#include "core/packet_format.h"

#include <cstdlib>

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
    const std::string_view text(reinterpret_cast<const char*>(data), size);
    const ds::FormatResult result = ds::parsePacketFormat(text);
    if (const auto* format = std::get_if<ds::PacketFormat>(&result)) {
        const std::vector<double> values(format->fields.size(), 1.0);
        if (ds::encodePacket(*format, values).size() > format->maxPacketSize()) {
            std::abort();
        }
    } else if (std::get<ds::FormatError>(result).english().empty()) {
        std::abort();
    }
    return 0;
}
