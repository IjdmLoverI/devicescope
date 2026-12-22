#include "core/packet_format.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <limits>

namespace ds {

std::size_t fieldSize(FieldType type) noexcept {
    switch (type) {
    case FieldType::U8:
    case FieldType::I8:
    case FieldType::Bool:
        return 1;
    case FieldType::U16:
    case FieldType::I16:
        return 2;
    case FieldType::U32:
    case FieldType::I32:
    case FieldType::F32:
        return 4;
    case FieldType::U64:
    case FieldType::I64:
    case FieldType::F64:
        return 8;
    }
    return 0;
}

std::size_t PacketFormat::headerSize() const noexcept {
    return start.size() + (length ? length->size : 0);
}

std::size_t PacketFormat::fieldsSize() const noexcept {
    return fields.empty() ? 0 : fields.back().position + fieldSize(fields.back().type);
}

std::size_t PacketFormat::maxPayload() const noexcept {
    return length ? length->maxPayload : fieldsSize();
}

std::size_t PacketFormat::maxPacketSize() const noexcept {
    return packetSize(maxPayload());
}

std::size_t PacketFormat::packetSize(std::size_t payloadSize) const noexcept {
    return headerSize() + payloadSize + checksumSize(checksum.kind);
}

std::optional<std::size_t> PacketFormat::sequenceIndex() const noexcept {
    for (std::size_t i = 0; i < fields.size(); ++i) {
        if (fields[i].role == FieldRole::Sequence) {
            return i;
        }
    }
    return std::nullopt;
}

std::string FormatError::english() const {
    std::string out;
    if (line > 0) {
        out += "line " + std::to_string(line) + ", column " + std::to_string(column);
    }
    if (!path.empty()) {
        out += (out.empty() ? "" : ", ") + path;
    }
    return out.empty() ? message.english() : out + ": " + message.english();
}

std::uint64_t readFieldBits(const PacketFormat& format, const Field& field,
                            ByteView payload) noexcept {
    return readUnsigned(payload.subspan(field.position, fieldSize(field.type)), format.order);
}

double readField(const PacketFormat& format, const Field& field, ByteView payload) noexcept {
    const std::uint64_t bits = readFieldBits(format, field, payload);
    double raw = 0;
    switch (field.type) {
    case FieldType::U8:
    case FieldType::U16:
    case FieldType::U32:
    case FieldType::U64:
        raw = static_cast<double>(bits);
        break;
    case FieldType::I8:
        raw = static_cast<std::int8_t>(bits);
        break;
    case FieldType::I16:
        raw = static_cast<std::int16_t>(bits);
        break;
    case FieldType::I32:
        raw = static_cast<std::int32_t>(bits);
        break;
    case FieldType::I64:
        raw = static_cast<double>(static_cast<std::int64_t>(bits));
        break;
    case FieldType::F32:
        raw = static_cast<double>(std::bit_cast<float>(static_cast<std::uint32_t>(bits)));
        break;
    case FieldType::F64:
        raw = std::bit_cast<double>(bits);
        break;
    case FieldType::Bool:
        raw = bits != 0 ? 1 : 0;
        break;
    }
    return raw * field.scale + field.offset;
}

namespace {

/// Rounds to the nearest whole number the type can hold.
template <typename Integer> std::uint64_t toIntegerBits(double raw) {
    using Limits = std::numeric_limits<Integer>;
    if (std::isnan(raw)) {
        return 0;
    }
    const double rounded = std::round(raw);
    if (rounded <= static_cast<double>(Limits::min())) {
        return static_cast<std::uint64_t>(Limits::min());
    }
    if (rounded >= static_cast<double>(Limits::max())) {
        return static_cast<std::uint64_t>(Limits::max());
    }
    return static_cast<std::uint64_t>(static_cast<Integer>(rounded));
}

std::uint64_t toBits(FieldType type, double raw) {
    switch (type) {
    case FieldType::U8:
        return toIntegerBits<std::uint8_t>(raw);
    case FieldType::I8:
        return toIntegerBits<std::int8_t>(raw);
    case FieldType::U16:
        return toIntegerBits<std::uint16_t>(raw);
    case FieldType::I16:
        return toIntegerBits<std::int16_t>(raw);
    case FieldType::U32:
        return toIntegerBits<std::uint32_t>(raw);
    case FieldType::I32:
        return toIntegerBits<std::int32_t>(raw);
    case FieldType::U64:
        return toIntegerBits<std::uint64_t>(raw);
    case FieldType::I64:
        return toIntegerBits<std::int64_t>(raw);
    case FieldType::F32:
        return std::bit_cast<std::uint32_t>(static_cast<float>(raw));
    case FieldType::F64:
        return std::bit_cast<std::uint64_t>(raw);
    case FieldType::Bool:
        return raw != 0 ? 1 : 0;
    }
    return 0;
}

} // namespace

Bytes encodePacket(const PacketFormat& format, std::span<const double> values) {
    Bytes packet = format.start;
    if (format.length) {
        const std::size_t payload = format.fieldsSize();
        const std::size_t number =
            format.length->counts == LengthCounts::Payload ? payload : format.packetSize(payload);
        appendUnsigned(packet, number, format.length->size, format.order);
    }
    for (std::size_t i = 0; i < format.fields.size(); ++i) {
        const Field& field = format.fields[i];
        const double value = i < values.size() ? values[i] : 0.0;
        appendUnsigned(packet, toBits(field.type, (value - field.offset) / field.scale),
                       fieldSize(field.type), format.order);
    }
    std::size_t from = 0;
    if (format.checksum.from == ChecksumFrom::Length) {
        from = format.start.size();
    } else if (format.checksum.from == ChecksumFrom::Payload) {
        from = format.headerSize();
    }
    const std::uint32_t sum = checksum(format.checksum.kind, ByteView(packet).subspan(from));
    appendUnsigned(packet, sum, checksumSize(format.checksum.kind), format.checksum.order);
    return packet;
}

} // namespace ds
