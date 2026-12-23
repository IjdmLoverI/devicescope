#pragma once

#include "core/bytes.h"

#include <optional>
#include <string_view>

namespace ds {

enum class ChecksumKind {
    None,
    Sum8,
    Sum16,
    Crc16Modbus,
    Crc16CcittFalse,
    Crc16Xmodem,
    Crc16Kermit,
    Crc32,
};

[[nodiscard]] std::uint32_t checksum(ChecksumKind kind, ByteView bytes) noexcept;
[[nodiscard]] std::size_t checksumSize(ChecksumKind kind) noexcept;
[[nodiscard]] std::optional<ChecksumKind> checksumFromName(std::string_view name) noexcept;
/// All names that a packet description may use, for error messages.
[[nodiscard]] std::string_view checksumNames() noexcept;

} // namespace ds
