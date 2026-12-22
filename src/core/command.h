#pragma once

#include "core/decoder.h"

#include <chrono>
#include <variant>

namespace ds {

/// A line to send, as the user wrote it.
struct Command {
    enum class Encoding { Text, Hex };
    enum class LineEnd { None, Cr, Lf, CrLf };

    std::string name{};
    /// "{id}" is replaced by a number that is new for every command: decimal digits in a text, one
    /// byte in hex. When the device repeats it in the answer, answers can never be mixed up.
    std::string line{};
    Encoding encoding = Encoding::Text;
    LineEnd lineEnd = LineEnd::CrLf;
    /// Wait for an answer, or finish as soon as the bytes are sent.
    bool wantsReply = true;
    /// How the answer begins, in the same encoding and with the same "{id}". Empty: any answer.
    std::string replyStart{};
    std::chrono::milliseconds timeout{1000};
};

/// A command ready to be sent.
struct PreparedCommand {
    Bytes bytes;
    Bytes replyStart;
    /// The answer carries the number of the command.
    bool numbered = false;
};

/// Returns a message when the line or the answer is not written correctly.
[[nodiscard]] std::variant<PreparedCommand, Message> prepareCommand(const Command& command,
                                                                    std::uint64_t id);

/// Finds one answer among everything that is received.
///
/// An answer is a text line, a packet or other bytes that begin in the expected way. Packets with
/// values do not count as "any answer": the device sends them on its own.
class ReplyMatcher {
public:
    /// Bytes of an answer in hex may come in pieces; it is complete after this pause.
    static constexpr Micros kPause = std::chrono::milliseconds(40);
    static constexpr std::size_t kLongest = 1024;

    ReplyMatcher(Command::Encoding encoding, Bytes start);

    /// Returns the answer when this entry completes it.
    [[nodiscard]] std::optional<Bytes> offer(const LogEntry& entry);
    /// Call from time to time while nothing arrives.
    [[nodiscard]] std::optional<Bytes> idle(Micros now);

private:
    [[nodiscard]] std::optional<Bytes> offerText(ByteView bytes);
    [[nodiscard]] std::optional<Bytes> offerRaw(const LogEntry& entry);
    [[nodiscard]] std::optional<Bytes> take();

    Command::Encoding m_encoding;
    Bytes m_start;
    Bytes m_collected;
    /// The collected raw bytes begin with the expected start.
    bool m_found = false;
    Micros m_lastAt{0};
};

enum class CommandState { Queued, Sending, Waiting, Replied, Sent, TimedOut, Failed };

/// A command in the list on the screen.
struct CommandRecord {
    std::uint64_t id = 0;
    std::int64_t wallMs = 0;
    std::string name;
    CommandState state = CommandState::Queued;
    /// The answer as text or hex, like the command.
    std::string reply;
    /// Why the command failed or what it waits for.
    Message detail;
    std::chrono::milliseconds took{0};
};

} // namespace ds
