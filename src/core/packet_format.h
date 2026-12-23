#pragma once

#include "core/bytes.h"
#include "core/checksum.h"
#include "core/message.h"

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace ds {

enum class FieldType { U8, I8, U16, I16, U32, I32, U64, I64, F32, F64, Bool };
enum class FieldRole {
    Value,
    /// A packet number that grows by one; it is used to count lost packets.
    Sequence,
};

[[nodiscard]] std::size_t fieldSize(FieldType type) noexcept;

struct Field {
    std::string name;
    /// Text for people. `labelUk` falls back to `label`, and `label` to `name`.
    std::string label;
    std::string labelUk;
    FieldType type = FieldType::U8;
    FieldRole role = FieldRole::Value;
    /// value = raw * scale + offset
    double scale = 1.0;
    double offset = 0.0;
    std::string unit;
    std::string unitUk;
    int decimals = 0;
    /// Normal range. A value outside it raises a limit event.
    std::optional<double> min;
    std::optional<double> max;
    /// Place inside the payload, counted by the loader.
    std::size_t position = 0;
};

/// The field is shown as "yes" and "no". With a scale or an offset it is a number like any other.
[[nodiscard]] inline bool isYesNo(const Field& field) noexcept {
    return field.type == FieldType::Bool && field.scale == 1.0 && field.offset == 0.0;
}

enum class LengthCounts {
    /// Only the payload.
    Payload,
    /// The whole packet, from the first start byte to the last checksum byte.
    Packet,
};

struct LengthField {
    std::size_t size = 1;
    LengthCounts counts = LengthCounts::Payload;
    /// The largest payload the parser accepts. A bigger number means a damaged packet.
    std::size_t maxPayload = 0;
};

enum class ChecksumFrom { Start, Length, Payload };

struct ChecksumRule {
    ChecksumKind kind = ChecksumKind::None;
    ByteOrder order = ByteOrder::Little;
    ChecksumFrom from = ChecksumFrom::Start;
};

/// Packet = start bytes, optional length, payload with the fields, checksum.
struct PacketFormat {
    /// `nameUk` falls back to `name`.
    std::string name;
    std::string nameUk;
    std::string description;
    ByteOrder order = ByteOrder::Little;
    Bytes start;
    std::optional<LengthField> length;
    std::vector<Field> fields;
    ChecksumRule checksum;
    /// The text this description was read from; a recording keeps a copy of it.
    std::string sourceText;

    [[nodiscard]] std::size_t headerSize() const noexcept;
    /// Bytes taken by the fields. A packet with a length may carry more; the rest is ignored.
    [[nodiscard]] std::size_t fieldsSize() const noexcept;
    [[nodiscard]] std::size_t maxPayload() const noexcept;
    [[nodiscard]] std::size_t maxPacketSize() const noexcept;
    [[nodiscard]] std::size_t packetSize(std::size_t payloadSize) const noexcept;
    [[nodiscard]] std::optional<std::size_t> sequenceIndex() const noexcept;
};

/// What is wrong in a description file and where.
struct FormatError {
    /// Counted from 1; 0 when the error is not tied to a place (for example, no such file).
    std::size_t line = 0;
    std::size_t column = 0;
    /// Place in the JSON tree, for example "fields[2].type".
    std::string path;
    Message message;

    /// "line 12, column 15, fields[2].type: Unknown value ..."
    [[nodiscard]] std::string english() const;
};

using FormatResult = std::variant<PacketFormat, FormatError>;

[[nodiscard]] FormatResult parsePacketFormat(std::string_view json);
[[nodiscard]] FormatResult loadPacketFormat(const std::filesystem::path& file);

/// Raw unsigned bits of a field; used for packet numbers.
[[nodiscard]] std::uint64_t readFieldBits(const PacketFormat& format, const Field& field,
                                          ByteView payload) noexcept;
/// Value of a field after scale and offset. The payload must hold all fields.
[[nodiscard]] double readField(const PacketFormat& format, const Field& field,
                               ByteView payload) noexcept;

/// Builds a correct packet from values given in the order of the fields.
[[nodiscard]] Bytes encodePacket(const PacketFormat& format, std::span<const double> values);

} // namespace ds
