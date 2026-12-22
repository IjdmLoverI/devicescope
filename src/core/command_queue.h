#pragma once

#include "core/command.h"

#include <deque>

namespace ds {

/// Sends commands one at a time and gives every answer to the right one.
///
/// The danger is an answer that comes after its timeout: the next command must not take it for
/// its own. A numbered command is safe by itself. After the timeout of a command without a number
/// the queue holds the next one for a while: either the late answer comes and is thrown away, or
/// the device has kept quiet long enough.
///
/// The class has no clock, no thread and no connection; its owner calls it and does what it says.
class CommandQueue {
public:
    static constexpr std::size_t kLargest = 16;
    /// The shortest wait for a late answer; a command with a longer timeout waits that long.
    static constexpr std::chrono::milliseconds kSettle{2000};

    class Owner {
    public:
        Owner() = default;
        Owner(const Owner&) = delete;
        Owner& operator=(const Owner&) = delete;
        Owner(Owner&&) = delete;
        Owner& operator=(Owner&&) = delete;
        virtual ~Owner() = default;

        virtual void transmit(std::uint64_t id, const Bytes& bytes) = 0;
        virtual void changed(const CommandRecord& record) = 0;
        virtual void lateReply(const std::string& commandName, const std::string& reply) = 0;
        /// The bytes of a command are stuck in the connection and could still leave at any moment.
        /// The owner must drop the connection, which throws them away, and call disconnected().
        virtual void stuck() = 0;
    };

    explicit CommandQueue(Owner& owner) : m_owner(owner) {}

    void add(Command command, std::uint64_t id, std::int64_t wallMs, Micros now);
    /// The system took all bytes. The time for the answer starts here.
    void sent(std::uint64_t id, Micros now);
    void notSent(std::uint64_t id, Micros now);
    void received(const LogEntry& entry);
    void tick(Micros now);
    /// The connection is over: nothing that waits will be answered.
    void disconnected(Micros now);
    /// False when received() has nothing to look for.
    [[nodiscard]] bool busy() const { return m_current || !m_late.empty() || !m_waiting.empty(); }
    /// A command is on its way or waits for its answer; the device may be quiet for a good reason.
    [[nodiscard]] bool expectsReply() const { return m_current.has_value(); }

private:
    struct Item {
        Command command;
        CommandRecord record;
        PreparedCommand prepared;
    };
    struct Late {
        std::string name;
        ReplyMatcher matcher;
        Command::Encoding encoding;
        Micros until;
        /// The next command has to wait until this is over.
        bool blocks;
    };

    /// Gives something received to the one command that recognises it.
    template <typename Offer> void deliver(Offer offer, Micros at);
    void next(Micros now);
    void finish(CommandState state, Message detail, Micros now);
    void fail(Item& item, const Message& reason);
    void replied(const Bytes& reply, Micros now);

    Owner& m_owner;
    std::deque<Item> m_waiting;
    std::optional<Item> m_current;
    std::optional<ReplyMatcher> m_matcher;
    LineSplitter m_lines;
    Micros m_sentAt{0};
    std::deque<Late> m_late;
};

} // namespace ds
