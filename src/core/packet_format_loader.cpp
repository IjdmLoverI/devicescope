#include "core/packet_format.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <fstream>
#include <initializer_list>
#include <iterator>
#include <optional>
#include <set>
#include <vector>

namespace ds {

namespace {

using Json = nlohmann::json;

constexpr std::size_t kMaxFileSize = std::size_t{1024} * 1024;
constexpr std::size_t kMaxStartBytes = 8;
constexpr std::size_t kMaxFields = 64;
constexpr std::size_t kMaxPayload = 4096;
constexpr std::size_t kMaxText = 200;

struct TypeName {
    std::string_view text;
    FieldType type;
};

constexpr std::array kTypes{
    TypeName{"u8", FieldType::U8},     TypeName{"i8", FieldType::I8},
    TypeName{"u16", FieldType::U16},   TypeName{"i16", FieldType::I16},
    TypeName{"u32", FieldType::U32},   TypeName{"i32", FieldType::I32},
    TypeName{"u64", FieldType::U64},   TypeName{"i64", FieldType::I64},
    TypeName{"f32", FieldType::F32},   TypeName{"f64", FieldType::F64},
    TypeName{"bool", FieldType::Bool},
};
constexpr const char* kTypeNames = "u8, i8, u16, i16, u32, i32, u64, i64, f32, f64, bool";

constexpr const char* kUnknownValue =
    QT_TRANSLATE_NOOP("FormatError", "Unknown value \"%1\". Allowed: %2");
constexpr const char* kEmptyName = QT_TRANSLATE_NOOP("FormatError", "The name must not be empty");

/// Leaves the reader from any depth. It never crosses the public functions of this file.
struct LoadFailure {
    FormatError error;
};

class Reader {
public:
    explicit Reader(std::string_view text) : m_text(text) {}

    PacketFormat read(const Json& root) const;
    [[nodiscard]] FormatError errorAt(std::size_t position, std::string path,
                                      Message message) const;

private:
    [[noreturn]] void fail(const Json& at, const std::string& path, Message message) const {
        throw LoadFailure{errorAt(at.start_pos(), path, std::move(message))};
    }

    void checkObject(const Json& value, const std::string& path,
                     std::initializer_list<std::string_view> allowed) const;
    [[nodiscard]] const Json& required(const Json& object, const std::string& path,
                                       const char* key) const;
    [[nodiscard]] std::string text(const Json& value, const std::string& path) const;
    [[nodiscard]] std::string optionalText(const Json& object, const std::string& path,
                                           const char* key) const;
    [[nodiscard]] double number(const Json& value, const std::string& path) const;
    [[nodiscard]] std::size_t count(const Json& value, const std::string& path, std::size_t least,
                                    std::size_t most) const;
    [[nodiscard]] ByteOrder byteOrder(const Json& value, const std::string& path) const;
    [[nodiscard]] FieldType fieldType(const Json& value, const std::string& path) const;

    [[nodiscard]] Bytes startBytes(const Json& value) const;
    struct TwoTexts {
        std::string en;
        std::string uk;
    };
    /// A text, or an object with the same text in English and Ukrainian. No such key: empty.
    [[nodiscard]] TwoTexts twoTexts(const Json& object, const std::string& path,
                                    const char* key) const;
    void readRole(const Json& object, const std::string& path, Field& result) const;
    void readNumbers(const Json& object, const std::string& path, Field& result) const;
    [[nodiscard]] Field field(const Json& value, const std::string& path) const;
    [[nodiscard]] std::vector<Field> fields(const Json& list) const;
    [[nodiscard]] LengthField length(const Json& value, std::size_t fieldsSize) const;
    [[nodiscard]] ChecksumRule checksumRule(const Json& value, const PacketFormat& format) const;

    std::string_view m_text;
};

std::string join(const std::string& path, std::string_view key) {
    return path.empty() ? std::string(key) : path + "." + std::string(key);
}

std::string shortNumber(double value) {
    std::array<char, 32> buffer{};
    const auto end = std::to_chars(buffer.data(), buffer.data() + buffer.size(), value);
    return {buffer.data(), end.ptr};
}

/// Digits after the point that a number has: 0.25 needs two, 1.5 needs one, 10 needs none.
int decimalsOf(double value) {
    constexpr int kMost = 6; // 1/3 has no end
    double scaled = std::abs(value);
    for (int digits = 0; digits < kMost; ++digits) {
        if (std::abs(scaled - std::round(scaled)) <= scaled * 1e-9) {
            return digits;
        }
        scaled *= 10;
    }
    return kMost;
}

bool isFraction(FieldType type) {
    return type == FieldType::F32 || type == FieldType::F64;
}

FormatError Reader::errorAt(std::size_t position, std::string path, Message message) const {
    FormatError error;
    error.path = std::move(path);
    error.message = std::move(message);
    error.line = 1;
    error.column = 1;
    for (const char c : m_text.substr(0, std::min(position, m_text.size()))) {
        if (c == '\n') {
            ++error.line;
            error.column = 1;
        } else if ((static_cast<unsigned char>(c) & 0xC0U) != 0x80U) {
            // Only the first byte of a UTF-8 character moves the column.
            ++error.column;
        }
    }
    return error;
}

void Reader::checkObject(const Json& value, const std::string& path,
                         std::initializer_list<std::string_view> allowed) const {
    if (!value.is_object()) {
        fail(value, path, Message(QT_TRANSLATE_NOOP("FormatError", "An object { } is expected")));
    }
    for (const auto& [key, item] : value.items()) {
        if (std::ranges::find(allowed, key) != allowed.end()) {
            continue;
        }
        std::string names;
        for (const std::string_view name : allowed) {
            names += (names.empty() ? "" : ", ") + std::string(name);
        }
        // Point at the name itself, not at its value.
        const std::size_t valueAt = item.start_pos();
        const std::size_t keyAt = m_text.rfind("\"" + key + "\"", valueAt);
        throw LoadFailure{errorAt(
            keyAt == std::string_view::npos ? valueAt : keyAt, join(path, key),
            Message(QT_TRANSLATE_NOOP("FormatError", "Unknown setting \"%1\". Allowed here: %2"),
                    {key, names}))};
    }
}

const Json& Reader::required(const Json& object, const std::string& path, const char* key) const {
    const auto found = object.find(key);
    if (found == object.end()) {
        fail(object, path,
             Message(QT_TRANSLATE_NOOP("FormatError", "The setting \"%1\" is missing"), {key}));
    }
    return *found;
}

std::string Reader::text(const Json& value, const std::string& path) const {
    if (!value.is_string()) {
        fail(value, path, Message(QT_TRANSLATE_NOOP("FormatError", "A text is expected")));
    }
    auto result = value.get<std::string>();
    if (result.size() > kMaxText) {
        fail(value, path,
             Message(QT_TRANSLATE_NOOP("FormatError", "The text is longer than %1 bytes"),
                     {std::to_string(kMaxText)}));
    }
    return result;
}

std::string Reader::optionalText(const Json& object, const std::string& path,
                                 const char* key) const {
    const auto found = object.find(key);
    return found == object.end() ? std::string() : text(*found, join(path, key));
}

double Reader::number(const Json& value, const std::string& path) const {
    if (!value.is_number()) {
        fail(value, path, Message(QT_TRANSLATE_NOOP("FormatError", "A number is expected")));
    }
    return value.get<double>();
}

std::size_t Reader::count(const Json& value, const std::string& path, std::size_t least,
                          std::size_t most) const {
    if (value.is_number_unsigned()) {
        const auto result = value.get<std::uint64_t>();
        if (result >= least && result <= most) {
            return static_cast<std::size_t>(result);
        }
    }
    fail(value, path,
         Message(QT_TRANSLATE_NOOP("FormatError", "A whole number from %1 to %2 is expected"),
                 {std::to_string(least), std::to_string(most)}));
}

ByteOrder Reader::byteOrder(const Json& value, const std::string& path) const {
    const std::string name = text(value, path);
    if (name == "little") {
        return ByteOrder::Little;
    }
    if (name == "big") {
        return ByteOrder::Big;
    }
    fail(value, path, Message(kUnknownValue, {name, "little, big"}));
}

FieldType Reader::fieldType(const Json& value, const std::string& path) const {
    const std::string name = text(value, path);
    for (const TypeName& type : kTypes) {
        if (type.text == name) {
            return type.type;
        }
    }
    fail(value, path, Message(kUnknownValue, {name, kTypeNames}));
}

Bytes Reader::startBytes(const Json& value) const {
    const std::string source = text(value, "start");
    HexResult hex = parseHex(source);
    if (!hex.ok) {
        // +1 skips the opening quote.
        throw LoadFailure{
            errorAt(value.start_pos() + 1 + hex.errorAt, "start",
                    Message(QT_TRANSLATE_NOOP("FormatError",
                                              "\"%1\" is not a row of hex bytes such as \"AA 55\""),
                            {source}))};
    }
    if (hex.bytes.empty() || hex.bytes.size() > kMaxStartBytes) {
        fail(value, "start",
             Message(QT_TRANSLATE_NOOP("FormatError", "From 1 to %1 start bytes are expected"),
                     {std::to_string(kMaxStartBytes)}));
    }
    return std::move(hex.bytes);
}

Reader::TwoTexts Reader::twoTexts(const Json& object, const std::string& path,
                                  const char* key) const {
    TwoTexts result;
    const auto value = object.find(key);
    if (value == object.end()) {
        return result;
    }
    const std::string at = join(path, key);
    if (value->is_object()) {
        checkObject(*value, at, {"en", "uk"});
        result.en = text(required(*value, at, "en"), join(at, "en"));
        result.uk = optionalText(*value, at, "uk");
    } else {
        result.en = text(*value, at);
    }
    if (result.uk.empty()) {
        result.uk = result.en;
    }
    return result;
}

void Reader::readRole(const Json& object, const std::string& path, Field& result) const {
    const auto role = object.find("role");
    if (role == object.end()) {
        return;
    }
    const std::string at = join(path, "role");
    const std::string name = text(*role, at);
    if (name == "value") {
        return;
    }
    if (name != "sequence") {
        fail(*role, at, Message(kUnknownValue, {name, "value, sequence"}));
    }
    if (isFraction(result.type) || result.type == FieldType::Bool) {
        fail(*role, at,
             Message(QT_TRANSLATE_NOOP("FormatError",
                                       "A packet number must have a whole number type")));
    }
    result.role = FieldRole::Sequence;
}

void Reader::readNumbers(const Json& object, const std::string& path, Field& result) const {
    if (const auto scale = object.find("scale"); scale != object.end()) {
        result.scale = number(*scale, join(path, "scale"));
        if (result.scale == 0) {
            fail(*scale, join(path, "scale"),
                 Message(QT_TRANSLATE_NOOP("FormatError", "The scale must not be zero")));
        }
    }
    if (const auto offset = object.find("offset"); offset != object.end()) {
        result.offset = number(*offset, join(path, "offset"));
    }
    if (const auto decimals = object.find("decimals"); decimals != object.end()) {
        result.decimals = static_cast<int>(count(*decimals, join(path, "decimals"), 0, 9));
    } else if (isFraction(result.type)) {
        result.decimals = 3;
    } else {
        result.decimals = std::max(decimalsOf(result.scale), decimalsOf(result.offset));
    }
    if (const auto min = object.find("min"); min != object.end()) {
        result.min = number(*min, join(path, "min"));
    }
    if (const auto max = object.find("max"); max != object.end()) {
        result.max = number(*max, join(path, "max"));
        if (result.min && *result.min > *result.max) {
            fail(*max, join(path, "max"),
                 Message(QT_TRANSLATE_NOOP("FormatError", "The maximum %1 is below the minimum %2"),
                         {shortNumber(*result.max), shortNumber(*result.min)}));
        }
    }
}

Field Reader::field(const Json& value, const std::string& path) const {
    checkObject(
        value, path,
        {"name", "label", "type", "role", "scale", "offset", "unit", "decimals", "min", "max"});
    Field result;
    const Json& name = required(value, path, "name");
    result.name = text(name, join(path, "name"));
    if (result.name.empty()) {
        fail(name, join(path, "name"), Message(kEmptyName));
    }
    result.type = fieldType(required(value, path, "type"), join(path, "type"));
    TwoTexts unit = twoTexts(value, path, "unit");
    result.unit = std::move(unit.en);
    result.unitUk = std::move(unit.uk);
    const TwoTexts label = twoTexts(value, path, "label");
    result.label = label.en.empty() ? result.name : label.en;
    result.labelUk = label.uk.empty() ? result.label : label.uk;
    readRole(value, path, result);
    readNumbers(value, path, result);
    return result;
}

std::vector<Field> Reader::fields(const Json& list) const {
    if (!list.is_array() || list.empty() || list.size() > kMaxFields) {
        fail(list, "fields",
             Message(QT_TRANSLATE_NOOP("FormatError", "A list [ ] of 1 to %1 fields is expected"),
                     {std::to_string(kMaxFields)}));
    }
    std::vector<Field> result;
    std::set<std::string> names;
    std::size_t position = 0;
    bool hasSequence = false;
    for (std::size_t i = 0; i < list.size(); ++i) {
        const std::string path = "fields[" + std::to_string(i) + "]";
        Field item = field(list[i], path);
        if (!names.insert(item.name).second) {
            fail(list[i].at("name"), join(path, "name"),
                 Message(QT_TRANSLATE_NOOP("FormatError", "The name \"%1\" is used twice"),
                         {item.name}));
        }
        if (item.role == FieldRole::Sequence) {
            if (hasSequence) {
                fail(list[i].at("role"), join(path, "role"),
                     Message(QT_TRANSLATE_NOOP("FormatError",
                                               "Only one field can be the packet number")));
            }
            hasSequence = true;
        }
        item.position = position;
        position += fieldSize(item.type);
        result.push_back(std::move(item));
    }
    return result;
}

LengthField Reader::length(const Json& value, std::size_t fieldsSize) const {
    checkObject(value, "length", {"type", "counts", "max"});
    LengthField result;
    const Json& type = required(value, "length", "type");
    const FieldType lengthType = fieldType(type, "length.type");
    if (lengthType != FieldType::U8 && lengthType != FieldType::U16 &&
        lengthType != FieldType::U32) {
        fail(type, "length.type",
             Message(kUnknownValue, {type.get<std::string>(), "u8, u16, u32"}));
    }
    result.size = fieldSize(lengthType);
    if (const auto counts = value.find("counts"); counts != value.end()) {
        const std::string name = text(*counts, "length.counts");
        if (name == "packet") {
            result.counts = LengthCounts::Packet;
        } else if (name != "payload") {
            fail(*counts, "length.counts", Message(kUnknownValue, {name, "payload, packet"}));
        }
    }
    // No default: with a small one the longer packets of a newer device would all look broken, and
    // with a large one a damaged length could hold back many good packets.
    result.maxPayload =
        count(required(value, "length", "max"), "length.max", fieldsSize, kMaxPayload);
    return result;
}

ChecksumRule Reader::checksumRule(const Json& value, const PacketFormat& format) const {
    checkObject(value, "checksum", {"type", "byteOrder", "from"});
    ChecksumRule result;
    result.order = format.order;
    const Json& type = required(value, "checksum", "type");
    const std::string typeName = text(type, "checksum.type");
    const auto kind = checksumFromName(typeName);
    if (!kind) {
        fail(type, "checksum.type",
             Message(kUnknownValue, {typeName, std::string(checksumNames())}));
    }
    result.kind = *kind;
    if (const auto order = value.find("byteOrder"); order != value.end()) {
        result.order = byteOrder(*order, "checksum.byteOrder");
    }
    if (const auto from = value.find("from"); from != value.end()) {
        const std::string name = text(*from, "checksum.from");
        if (name == "length" && format.length) {
            result.from = ChecksumFrom::Length;
        } else if (name == "payload") {
            result.from = ChecksumFrom::Payload;
        } else if (name != "start") {
            fail(*from, "checksum.from",
                 Message(kUnknownValue,
                         {name, format.length ? "start, length, payload" : "start, payload"}));
        }
    }
    return result;
}

PacketFormat Reader::read(const Json& root) const {
    checkObject(root, "",
                {"name", "description", "byteOrder", "start", "length", "fields", "checksum"});
    PacketFormat format;
    format.sourceText = std::string(m_text);
    const Json& name = required(root, "", "name");
    TwoTexts names = twoTexts(root, "", "name");
    format.name = std::move(names.en);
    format.nameUk = std::move(names.uk);
    if (format.name.empty()) {
        fail(name, "name", Message(kEmptyName));
    }
    format.description = optionalText(root, "", "description");
    format.order = byteOrder(required(root, "", "byteOrder"), "byteOrder");
    format.start = startBytes(required(root, "", "start"));
    format.fields = fields(required(root, "", "fields"));
    if (const auto rule = root.find("length"); rule != root.end()) {
        format.length = length(*rule, format.fieldsSize());
    }
    if (const auto rule = root.find("checksum"); rule != root.end()) {
        format.checksum = checksumRule(*rule, format);
    }
    if (format.length && format.length->size == 1) {
        const std::size_t largest = format.length->counts == LengthCounts::Payload
                                        ? format.maxPayload()
                                        : format.maxPacketSize();
        if (largest > 0xFF) {
            fail(root.at("length").at("type"), "length.type",
                 Message(QT_TRANSLATE_NOOP("FormatError",
                                           "The packet is too long for a length of one byte")));
        }
    }
    return format;
}

/// Reads the text once before the real reading, for the two mistakes that the library does not
/// place: a number that no type can hold and a setting that is written twice.
class FirstLook final : public nlohmann::json_sax<Json> {
public:
    /// The mistake and its place, or nothing.
    struct Mistake {
        std::size_t position = 0;
        std::string path;
        Message message;
    };

    static std::optional<Mistake> at(std::string_view text) {
        const char* const begin = text.data();
        const char* last = begin;
        FirstLook look(text, last);
        Json::sax_parse(Walker{begin, &last}, Walker{begin + text.size(), &last}, &look);
        return std::move(look.m_mistake);
    }

    bool null() override { return true; }
    bool boolean(bool /*value*/) override { return true; }
    bool number_integer(number_integer_t /*value*/) override { return true; }
    bool number_unsigned(number_unsigned_t /*value*/) override { return true; }
    bool number_float(number_float_t /*value*/, const string_t& /*text*/) override { return true; }
    bool string(string_t& /*value*/) override { return true; }
    bool binary(binary_t& /*value*/) override { return true; }
    bool start_array(std::size_t /*size*/) override { return true; }
    bool end_array() override { return true; }
    bool start_object(std::size_t /*size*/) override {
        m_open.emplace_back();
        return true;
    }
    bool end_object() override {
        m_open.pop_back();
        return true;
    }
    bool key(string_t& name) override {
        if (m_open.back().insert(name).second) {
            return true;
        }
        // The closing quote was the last letter read; the name begins at the quote before it.
        const auto end = static_cast<std::size_t>(m_last - m_text.data());
        const std::size_t quote = end >= 2 ? m_text.rfind('"', end - 2) : std::string_view::npos;
        m_mistake = {.position = quote == std::string_view::npos ? 0 : quote,
                     .path = {},
                     .message = Message(
                         QT_TRANSLATE_NOOP("FormatError", "The setting \"%1\" is written twice"),
                         {name.substr(0, kMaxText)})};
        return false;
    }
    bool parse_error(std::size_t position, const std::string& /*token*/,
                     const nlohmann::detail::exception& error) override {
        const bool number = dynamic_cast<const Json::out_of_range*>(&error) != nullptr;
        m_mistake = {
            .position = position > 0 ? position - 1 : 0,
            .path = {},
            .message =
                number
                    ? Message(QT_TRANSLATE_NOOP("FormatError", "This number is too large"))
                    : Message(QT_TRANSLATE_NOOP(
                          "FormatError", "This is not valid JSON: a comma, a bracket or a quote is "
                                         "missing or extra near this place"))};
        return false;
    }

private:
    /// Goes over the text and tells how far the library has read.
    struct Walker {
        using iterator_category = std::input_iterator_tag;
        using value_type = char;
        using difference_type = std::ptrdiff_t;
        using pointer = const char*;
        using reference = const char&;

        const char* at = nullptr;
        const char** last = nullptr;

        reference operator*() const { return *at; }
        Walker& operator++() {
            *last = ++at;
            return *this;
        }
        Walker operator++(int) {
            const Walker old = *this;
            ++*this;
            return old;
        }
        bool operator==(const Walker& other) const { return at == other.at; }
    };

    FirstLook(std::string_view text, const char*& last) : m_text(text), m_last(last) {}

    std::string_view m_text;
    const char*& m_last;
    std::vector<std::set<std::string>> m_open;
    std::optional<Mistake> m_mistake;
};

FormatError plainError(Message message) {
    FormatError error;
    error.message = std::move(message);
    return error;
}

} // namespace

FormatResult parsePacketFormat(std::string_view json) {
    if (json.size() > kMaxFileSize) {
        return plainError(
            Message(QT_TRANSLATE_NOOP("FormatError", "The file is larger than 1 MB, this is not a "
                                                     "packet description")));
    }
    const Reader reader(json);
    if (std::optional<FirstLook::Mistake> mistake = FirstLook::at(json)) {
        return reader.errorAt(mistake->position, std::move(mistake->path),
                              std::move(mistake->message));
    }
    try {
        return reader.read(Json::parse(json));
    } catch (const LoadFailure& failure) {
        return failure.error;
    } catch (const Json::exception& error) {
        // Not expected after the checks above; still an answer, not a crash.
        return plainError(
            Message(QT_TRANSLATE_NOOP("FormatError", "Cannot read the file: %1"), {error.what()}));
    }
}

FormatResult loadPacketFormat(const std::filesystem::path& file) {
    std::ifstream stream(file, std::ios::binary);
    if (!stream) {
        return plainError(Message(QT_TRANSLATE_NOOP("FormatError", "Cannot open the file")));
    }
    std::string text(kMaxFileSize + 1, '\0');
    stream.read(text.data(), static_cast<std::streamsize>(text.size()));
    text.resize(static_cast<std::size_t>(stream.gcount()));
    if (text.starts_with("\xEF\xBB\xBF")) {
        text.erase(0, 3); // the mark that some Windows editors put first
    }
    return parsePacketFormat(text);
}

} // namespace ds
