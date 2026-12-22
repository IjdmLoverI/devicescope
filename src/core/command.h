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

/// Recognises the answer to one command.
///
/// An answer is a text line, a packet or other bytes that begin in the expected way. Packets with
/// values do not count as "any answer": the device sends them on its own.
class ReplyMatcher {
public:
    /// Bytes of an answer in hex may come in pieces; it is complete after this pause.
    static constexpr Micros kPause = std::chrono::milliseconds(40);
    /// A longer answer is shown cut, with a mark.
    static constexpr std::size_t kLongest = std::size_t{16} * 1024;

    ReplyMatcher(Command::Encoding encoding, Bytes start);

    // Each returns the answer when it is complete.

    /// A whole line without its end.
    [[nodiscard]] std::optional<Bytes> offerLine(ByteView line) const;
    [[nodiscard]] std::optional<Bytes> offerPacket(ByteView packet);
    /// Call from time to time while nothing arrives. The end of a swallowed answer is empty.
    [[nodiscard]] std::optional<Bytes> idle(Micros now);

    /// Takes bytes outside of packets, as they come. Returns how many of them, from the front, do
    /// not belong to this answer. The answer itself comes out of idle() or offerPacket().
    [[nodiscard]] std::size_t offerRaw(ByteView bytes, Micros at);
    /// Gives the first part of an answer that is too long and has not ended yet. The rest of it is
    /// swallowed, so nobody else takes it for an answer.
    [[nodiscard]] std::optional<Bytes> takeBeginning();
    [[nodiscard]] bool swallows() const { return m_swallows; }
    /// Forgets a half received answer: the connection was opened again.
    void startAgain();

private:
    [[nodiscard]] std::optional<Bytes> take();

    Command::Encoding m_encoding;
    Bytes m_start;
    /// Raw bytes; with `m_found` they begin with the expected start.
    Bytes m_collected;
    bool m_found = false;
    /// The beginning was already given away.
    bool m_swallows = false;
    Micros m_lastAt{0};
};

/// Puts lines together from pieces of any size.
class LineSplitter {
public:
    [[nodiscard]] std::vector<Bytes> feed(ByteView bytes);
    void clear() { m_line.clear(); }

private:
    Bytes m_line;
};

enum class CommandState { Queued, Sending, Waiting, Replied, Sent, TimedOut, Failed };

/// A command in the list on the screen.
struct CommandRecord {
    std::uint64_t id = 0;
    std::int64_t wallMs = 0;
    std::string name{};
    CommandState state = CommandState::Queued;
    /// The answer as text or hex, like the command.
    std::string reply{};
    /// Why the command failed or what it waits for.
    Message detail{};
    std::chrono::milliseconds took{0};
};

} // namespace ds
