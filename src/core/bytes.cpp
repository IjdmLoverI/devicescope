#include "core/bytes.h"

namespace ds {

namespace {

constexpr std::string_view kHexDigits = "0123456789ABCDEF";

int hexDigit(char c) noexcept {
    if (c >= '0' && c <= '9') {
        return c - '0';
    }
    if (c >= 'a' && c <= 'f') {
        return c - 'a' + 10;
    }
    if (c >= 'A' && c <= 'F') {
        return c - 'A' + 10;
    }
    return -1;
}

bool isSeparator(char c) noexcept {
    return c == ' ' || c == ',' || c == '\t' || c == '\r' || c == '\n';
}

} // namespace

std::uint64_t readUnsigned(ByteView bytes, ByteOrder order) noexcept {
    std::uint64_t value = 0;
    for (std::size_t i = 0; i < bytes.size(); ++i) {
        const std::size_t at = order == ByteOrder::Big ? i : bytes.size() - 1 - i;
        value = (value << 8U) | bytes[at];
    }
    return value;
}

void appendUnsigned(Bytes& out, std::uint64_t value, std::size_t size, ByteOrder order) {
    for (std::size_t i = 0; i < size; ++i) {
        const std::size_t shift = 8 * (order == ByteOrder::Big ? size - 1 - i : i);
        out.push_back(static_cast<std::uint8_t>((value >> shift) & 0xFFU));
    }
}

HexResult parseHex(std::string_view text) {
    HexResult result;
    std::size_t i = 0;
    bool atByteStart = true;
    while (i < text.size()) {
        if (isSeparator(text[i])) {
            ++i;
            atByteStart = true;
            continue;
        }
        if (atByteStart && text[i] == '0' && i + 1 < text.size() &&
            (text[i + 1] == 'x' || text[i + 1] == 'X')) {
            i += 2;
        }
        atByteStart = false;
        const int high = i < text.size() ? hexDigit(text[i]) : -1;
        if (high < 0) {
            result.errorAt = i;
            return result;
        }
        const int low = i + 1 < text.size() ? hexDigit(text[i + 1]) : -1;
        if (low < 0) {
            result.errorAt = i + 1;
            return result;
        }
        result.bytes.push_back(static_cast<std::uint8_t>((high << 4) | low));
        i += 2;
    }
    result.ok = true;
    return result;
}

std::string toHex(ByteView bytes) {
    std::string out;
    out.reserve(bytes.size() * 3);
    for (const std::uint8_t byte : bytes) {
        if (!out.empty()) {
            out += ' ';
        }
        out += kHexDigits[byte >> 4U];
        out += kHexDigits[byte & 0x0FU];
    }
    return out;
}

std::string toBinary(ByteView bytes) {
    std::string out;
    out.reserve(bytes.size() * 9);
    for (const std::uint8_t byte : bytes) {
        if (!out.empty()) {
            out += ' ';
        }
        for (unsigned bit = 8; bit-- > 0;) {
            out += ((byte >> bit) & 1U) != 0 ? '1' : '0';
        }
    }
    return out;
}

std::string toPrintable(ByteView bytes) {
    std::string out;
    out.reserve(bytes.size());
    for (const std::uint8_t byte : bytes) {
        out += byte >= 0x20 && byte < 0x7F ? static_cast<char>(byte) : '.';
    }
    return out;
}

} // namespace ds
