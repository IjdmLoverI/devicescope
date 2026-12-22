#include "core/checksum.h"

#include <array>

namespace ds {

namespace {

template <typename Word> using Table = std::array<Word, 256>;

/// Table for a CRC that takes the highest bit first.
consteval Table<std::uint16_t> makeForwardTable(std::uint16_t polynomial) {
    Table<std::uint16_t> table{};
    for (std::size_t i = 0; i < table.size(); ++i) {
        std::uint32_t crc = static_cast<std::uint32_t>(i) << 8U;
        for (int bit = 0; bit < 8; ++bit) {
            crc = (crc & 0x8000U) != 0 ? (crc << 1U) ^ polynomial : crc << 1U;
        }
        table[i] = static_cast<std::uint16_t>(crc & 0xFFFFU);
    }
    return table;
}

/// Table for a CRC that takes the lowest bit first; the polynomial is given bit-reversed.
template <typename Word> consteval Table<Word> makeReflectedTable(Word polynomial) {
    Table<Word> table{};
    for (std::size_t i = 0; i < table.size(); ++i) {
        auto crc = static_cast<std::uint32_t>(i);
        for (int bit = 0; bit < 8; ++bit) {
            crc = (crc & 1U) != 0 ? (crc >> 1U) ^ polynomial : crc >> 1U;
        }
        table[i] = static_cast<Word>(crc);
    }
    return table;
}

constexpr auto kForward1021 = makeForwardTable(0x1021);
constexpr auto kReflectedA001 = makeReflectedTable<std::uint16_t>(0xA001);
constexpr auto kReflected8408 = makeReflectedTable<std::uint16_t>(0x8408);
constexpr auto kReflectedCrc32 = makeReflectedTable<std::uint32_t>(0xEDB88320U);

std::uint32_t forward16(ByteView bytes, std::uint32_t crc) noexcept {
    for (const std::uint8_t byte : bytes) {
        crc = ((crc << 8U) ^ kForward1021[((crc >> 8U) ^ byte) & 0xFFU]) & 0xFFFFU;
    }
    return crc;
}

template <typename Word>
std::uint32_t reflected(const Table<Word>& table, ByteView bytes, std::uint32_t crc) noexcept {
    for (const std::uint8_t byte : bytes) {
        crc = (crc >> 8U) ^ table[(crc ^ byte) & 0xFFU];
    }
    return crc;
}

std::uint32_t sum(ByteView bytes) noexcept {
    std::uint32_t total = 0;
    for (const std::uint8_t byte : bytes) {
        total += byte;
    }
    return total;
}

struct Name {
    std::string_view text;
    ChecksumKind kind;
};

constexpr std::array kNames{
    Name{"none", ChecksumKind::None},
    Name{"sum8", ChecksumKind::Sum8},
    Name{"sum16", ChecksumKind::Sum16},
    Name{"crc16-modbus", ChecksumKind::Crc16Modbus},
    Name{"crc16-ccitt-false", ChecksumKind::Crc16CcittFalse},
    Name{"crc16-xmodem", ChecksumKind::Crc16Xmodem},
    Name{"crc16-kermit", ChecksumKind::Crc16Kermit},
    Name{"crc32", ChecksumKind::Crc32},
};

} // namespace

std::uint32_t checksum(ChecksumKind kind, ByteView bytes) noexcept {
    switch (kind) {
    case ChecksumKind::None:
        return 0;
    case ChecksumKind::Sum8:
        return sum(bytes) & 0xFFU;
    case ChecksumKind::Sum16:
        return sum(bytes) & 0xFFFFU;
    case ChecksumKind::Crc16Modbus:
        return reflected(kReflectedA001, bytes, 0xFFFFU);
    case ChecksumKind::Crc16CcittFalse:
        return forward16(bytes, 0xFFFFU);
    case ChecksumKind::Crc16Xmodem:
        return forward16(bytes, 0);
    case ChecksumKind::Crc16Kermit:
        return reflected(kReflected8408, bytes, 0);
    case ChecksumKind::Crc32:
        return ~reflected(kReflectedCrc32, bytes, 0xFFFFFFFFU);
    }
    return 0;
}

std::size_t checksumSize(ChecksumKind kind) noexcept {
    switch (kind) {
    case ChecksumKind::None:
        return 0;
    case ChecksumKind::Sum8:
        return 1;
    case ChecksumKind::Crc32:
        return 4;
    case ChecksumKind::Sum16:
    case ChecksumKind::Crc16Modbus:
    case ChecksumKind::Crc16CcittFalse:
    case ChecksumKind::Crc16Xmodem:
    case ChecksumKind::Crc16Kermit:
        return 2;
    }
    return 0;
}

std::optional<ChecksumKind> checksumFromName(std::string_view name) noexcept {
    for (const Name& entry : kNames) {
        if (entry.text == name) {
            return entry.kind;
        }
    }
    return std::nullopt;
}

std::string_view checksumNames() noexcept {
    return "none, sum8, sum16, crc16-modbus, crc16-ccitt-false, crc16-xmodem, crc16-kermit, crc32";
}

} // namespace ds
