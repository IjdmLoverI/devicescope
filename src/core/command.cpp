#include "core/command.h"

#include <algorithm>
#include <utility>

namespace ds {

namespace {

constexpr std::string_view kPlace = "{id}";
constexpr std::size_t kMaxLine = 1024;

/// Replaces every "{id}" and says whether there was one.
bool putNumber(std::string& text, const std::string& number) {
    bool found = false;
    for (std::size_t at = text.find(kPlace); at != std::string::npos;
         at = text.find(kPlace, at + number.size())) {
        text.replace(at, kPlace.size(), number);
        found = true;
    }
    return found;
}

std::optional<Bytes> toBytes(const std::string& text, Command::Encoding encoding) {
    if (encoding == Command::Encoding::Text) {
        const ByteView view = asBytes(text);
        return Bytes(view.begin(), view.end());
    }
    HexResult hex = parseHex(text);
    return hex.ok ? std::optional(std::move(hex.bytes)) : std::nullopt;
}

bool startsWith(ByteView bytes, ByteView start) {
    return bytes.size() >= start.size() && std::equal(start.begin(), start.end(), bytes.begin());
}

bool isDigit(std::uint8_t byte) {
    return byte >= '0' && byte <= '9';
}

/// "OK 1" is not the beginning of "OK 12": these are answers with different numbers.
bool lineStartsWith(ByteView line, ByteView start) {
    return startsWith(line, start) && (start.empty() || line.size() == start.size() ||
                                       !isDigit(start.back()) || !isDigit(line[start.size()]));
}

} // namespace

std::variant<PreparedCommand, Message> prepareCommand(const Command& command, std::uint64_t id) {
    // A byte from 1 to 255; zero is a usual filler and would match too easily.
    const std::string number = command.encoding == Command::Encoding::Text
                                   ? std::to_string(id)
                                   : toHex(Bytes{static_cast<std::uint8_t>(id % 255 + 1)});
    std::string line = command.line;
    std::string start = command.replyStart;
    putNumber(line, number);
    const bool numbered = putNumber(start, number);

    std::optional<Bytes> bytes = toBytes(line, command.encoding);
    std::optional<Bytes> startBytes = toBytes(start, command.encoding);
    if (!bytes || !startBytes) {
        return Message(QT_TRANSLATE_NOOP("Command", "\"%1\" is not a row of hex bytes"),
                       {bytes ? command.replyStart : command.line});
    }
    if (bytes->empty() && command.lineEnd == Command::LineEnd::None) {
        return Message(QT_TRANSLATE_NOOP("Command", "There is nothing to send"));
    }
    if (bytes->size() > kMaxLine) {
        return Message(QT_TRANSLATE_NOOP("Command", "The line is longer than %1 bytes"),
                       {std::to_string(kMaxLine)});
    }
    if (command.lineEnd == Command::LineEnd::Cr || command.lineEnd == Command::LineEnd::CrLf) {
        bytes->push_back('\r');
    }
    if (command.lineEnd == Command::LineEnd::Lf || command.lineEnd == Command::LineEnd::CrLf) {
        bytes->push_back('\n');
    }
    return PreparedCommand{*std::move(bytes), *std::move(startBytes), numbered};
}

ReplyMatcher::ReplyMatcher(Command::Encoding encoding, Bytes start)
    : m_encoding(encoding), m_start(std::move(start)) {}

std::optional<Bytes> ReplyMatcher::take() {
    m_found = false;
    m_swallows = false;
    return std::exchange(m_collected, {});
}

std::optional<Bytes> ReplyMatcher::offerLine(ByteView line) const {
    if (m_encoding != Command::Encoding::Text) {
        return std::nullopt;
    }
    if (lineStartsWith(line, m_start)) {
        return Bytes(line.begin(), line.end());
    }
    // Noise on the line may stick to the beginning of a good answer.
    const auto found = std::ranges::search(line, m_start).begin();
    Bytes rest(found, line.end());
    if (!rest.empty() && lineStartsWith(rest, m_start)) {
        return rest;
    }
    return std::nullopt;
}

std::optional<Bytes> ReplyMatcher::offerPacket(ByteView packet) {
    if (m_found) {
        return take(); // the packet ends the answer before it
    }
    if (!m_start.empty() && startsWith(packet, m_start)) {
        return Bytes(packet.begin(), packet.end());
    }
    return std::nullopt;
}

std::size_t ReplyMatcher::offerRaw(ByteView bytes, Micros at) {
    if (m_encoding != Command::Encoding::Hex) {
        return bytes.size();
    }
    if (m_found) {
        m_lastAt = at;
        if (!m_swallows) {
            const ByteView kept =
                bytes.first(std::min(bytes.size(), kLongest - m_collected.size()));
            m_collected.insert(m_collected.end(), kept.begin(), kept.end());
        }
        return 0;
    }
    const std::size_t before = m_collected.size();
    m_collected.insert(m_collected.end(), bytes.begin(), bytes.end());
    const auto found = std::ranges::search(m_collected, m_start).begin();
    if (found == m_collected.end()) {
        // Keep only what may be the beginning of the start.
        const std::size_t keep = std::min(m_collected.size(), m_start.size());
        m_collected.erase(m_collected.begin(),
                          m_collected.end() - static_cast<std::ptrdiff_t>(keep));
        return bytes.size();
    }
    const auto skipped = static_cast<std::size_t>(found - m_collected.begin());
    m_collected.erase(m_collected.begin(), found);
    m_collected.resize(std::min(m_collected.size(), kLongest));
    m_found = true;
    m_lastAt = at;
    return skipped > before ? skipped - before : 0;
}

std::optional<Bytes> ReplyMatcher::takeBeginning() {
    if (m_swallows || m_collected.size() < kLongest) {
        return std::nullopt;
    }
    m_swallows = true;
    return std::exchange(m_collected, {});
}

void ReplyMatcher::startAgain() {
    m_collected.clear();
    m_found = false;
    m_swallows = false;
}

std::optional<Bytes> ReplyMatcher::idle(Micros now) {
    return m_found && now - m_lastAt >= kPause ? take() : std::nullopt;
}

std::vector<Bytes> LineSplitter::feed(ByteView bytes) {
    std::vector<Bytes> lines;
    for (const std::uint8_t byte : bytes) {
        if (byte == '\r' || byte == '\n') {
            if (!m_line.empty()) {
                lines.push_back(std::exchange(m_line, {}));
            }
        } else if (m_line.size() < ReplyMatcher::kLongest) {
            m_line.push_back(byte);
        }
    }
    return lines;
}

} // namespace ds
