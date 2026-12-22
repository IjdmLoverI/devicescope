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
    return std::exchange(m_collected, {});
}

std::optional<Bytes> ReplyMatcher::offer(const LogEntry& entry) {
    if (entry.kind == LogKind::Sent) {
        return std::nullopt;
    }
    if (entry.kind == LogKind::Packet) {
        if (m_found) {
            return take(); // the packet ends the answer before it
        }
        if (!m_start.empty() && startsWith(entry.bytes, m_start)) {
            return entry.bytes;
        }
        return std::nullopt;
    }
    return m_encoding == Command::Encoding::Text ? offerText(entry.bytes) : offerRaw(entry);
}

std::optional<Bytes> ReplyMatcher::offerText(ByteView bytes) {
    for (const std::uint8_t byte : bytes) {
        if (byte != '\r' && byte != '\n') {
            if (m_collected.size() < kLongest) {
                m_collected.push_back(byte);
            }
            continue;
        }
        const Bytes line = std::exchange(m_collected, {});
        if (line.empty()) {
            continue;
        }
        if (lineStartsWith(line, m_start)) {
            return line;
        }
        // Noise on the line may stick to the beginning of a good answer.
        if (!m_start.empty()) {
            const auto found =
                std::search(line.begin(), line.end(), m_start.begin(), m_start.end());
            const Bytes rest(found, line.end());
            if (!rest.empty() && lineStartsWith(rest, m_start)) {
                return rest;
            }
        }
    }
    return std::nullopt;
}

std::optional<Bytes> ReplyMatcher::offerRaw(const LogEntry& entry) {
    m_lastAt = entry.at;
    m_collected.insert(m_collected.end(), entry.bytes.begin(), entry.bytes.end());
    if (!m_found) {
        const auto found =
            std::search(m_collected.begin(), m_collected.end(), m_start.begin(), m_start.end());
        if (found == m_collected.end()) {
            // Keep only what may be the beginning of the start.
            const std::size_t keep = std::min(m_collected.size(), m_start.size());
            m_collected.erase(m_collected.begin(),
                              m_collected.end() - static_cast<std::ptrdiff_t>(keep));
            return std::nullopt;
        }
        m_collected.erase(m_collected.begin(), found);
        m_found = true;
    }
    return m_collected.size() >= kLongest ? take() : std::nullopt;
}

std::optional<Bytes> ReplyMatcher::idle(Micros now) {
    return m_found && now - m_lastAt >= kPause ? take() : std::nullopt;
}

} // namespace ds
