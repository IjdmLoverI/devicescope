#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace ds {

using Bytes = std::vector<std::uint8_t>;
using ByteView = std::span<const std::uint8_t>;

enum class ByteOrder { Little, Big };

/// Reads an unsigned integer of 1 to 8 bytes.
[[nodiscard]] std::uint64_t readUnsigned(ByteView bytes, ByteOrder order) noexcept;

/// Appends the lowest `size` bytes of `value`.
void appendUnsigned(Bytes& out, std::uint64_t value, std::size_t size, ByteOrder order);

struct HexResult {
    Bytes bytes;
    bool ok = false;
    /// Position of the first character that is not valid, when `ok` is false.
    std::size_t errorAt = 0;
};

/// Reads "AA 55 0x01,ff" or "AA5501FF". Spaces, commas and 0x prefixes are allowed between bytes.
[[nodiscard]] HexResult parseHex(std::string_view text);

[[nodiscard]] std::string toHex(ByteView bytes);
[[nodiscard]] std::string toBinary(ByteView bytes);
/// Printable ASCII as is, everything else as a dot.
[[nodiscard]] std::string toPrintable(ByteView bytes);

[[nodiscard]] inline ByteView asBytes(std::string_view text) noexcept {
    return {reinterpret_cast<const std::uint8_t*>(text.data()), text.size()};
}

} // namespace ds
