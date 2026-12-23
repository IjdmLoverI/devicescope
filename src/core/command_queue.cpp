#include "core/command_queue.h"

#include <algorithm>
#include <utility>

namespace ds {

namespace {

/// A numbered answer may be very late and is still known; there is no reason to wait longer.
constexpr Micros kRememberNumbered = std::chrono::minutes(1);
constexpr std::size_t kMostLate = 16;

const Message& lostConnection() {
    static const Message text(QT_TRANSLATE_NOOP("Command", "The connection was lost"));
    return text;
}

std::string shown(const Bytes& reply, Command::Encoding encoding) {
    const std::string text =
        encoding == Command::Encoding::Text ? toPrintable(reply) : toHex(reply);
    return reply.size() < ReplyMatcher::kLongest ? text : text + " (cut)";
}

} // namespace

void CommandQueue::add(Command command, std::uint64_t id, std::int64_t wallMs, Micros now) {
    Item item{std::move(command), {}, {}};
    item.record.id = id;
    item.record.wallMs = wallMs;
    item.record.name = item.command.name.empty() ? item.command.line : item.command.name;
    std::variant<PreparedCommand, Message> prepared = prepareCommand(item.command, id);
    if (const auto* const error = std::get_if<Message>(&prepared)) {
        fail(item, *error);
        return;
    }
    item.prepared = std::get<PreparedCommand>(std::move(prepared));
    if (m_waiting.size() >= kLargest) {
        fail(item, Message(QT_TRANSLATE_NOOP("Command", "Too many commands are waiting")));
        return;
    }
    if (!busy()) {
        m_lines.clear(); // the beginning of a line from before is of no interest
    }
    m_waiting.push_back(std::move(item));
    next(now);
    if (!m_waiting.empty() && m_waiting.back().record.id == id) {
        CommandRecord& record = m_waiting.back().record;
        if (!m_current) {
            record.detail = Message(QT_TRANSLATE_NOOP(
                "Command", "Waits: the previous command may still get a late answer"));
        }
        m_owner.changed(record);
    }
}

void CommandQueue::fail(Item& item, const Message& reason) {
    item.record.state = CommandState::Failed;
    item.record.detail = reason;
    m_owner.changed(item.record);
}

void CommandQueue::next(Micros now) {
    std::erase_if(m_late, [now](const Late& late) { return now >= late.until; });
    const bool held = std::ranges::any_of(m_late, &Late::blocks);
    if (m_current || m_waiting.empty() || (held && !m_waiting.front().prepared.numbered)) {
        return;
    }
    m_current = std::move(m_waiting.front());
    m_waiting.pop_front();
    if (m_current->command.wantsReply) {
        // From now on, and not from the moment of sent(): a fast device may answer earlier.
        m_matcher.emplace(m_current->command.encoding, m_current->prepared.replyStart);
    }
    m_current->record.state = CommandState::Sending;
    m_current->record.detail = {};
    m_sentAt = now;
    m_owner.changed(m_current->record);
    m_owner.transmit(m_current->record.id, m_current->prepared.bytes);
}

void CommandQueue::sent(std::uint64_t id, Micros now) {
    if (!m_current || m_current->record.id != id ||
        m_current->record.state != CommandState::Sending) {
        return;
    }
    m_sentAt = now;
    if (!m_current->command.wantsReply) {
        finish(CommandState::Sent, {}, now);
        return;
    }
    m_current->record.state = CommandState::Waiting;
    m_owner.changed(m_current->record);
}

void CommandQueue::notSent(std::uint64_t id, Micros now) {
    if (m_current && m_current->record.id == id) {
        finish(CommandState::Failed,
               Message(QT_TRANSLATE_NOOP("Command", "Not sent: there is no connection")), now);
    }
}

void CommandQueue::finish(CommandState state, Message detail, Micros now) {
    m_current->record.state = state;
    m_current->record.detail = std::move(detail);
    m_current->record.took = std::chrono::duration_cast<std::chrono::milliseconds>(now - m_sentAt);
    const CommandRecord record = m_current->record;
    m_current.reset();
    m_matcher.reset();
    m_owner.changed(record);
    next(now);
}

void CommandQueue::replied(const Bytes& reply, Micros now) {
    m_current->record.reply = shown(reply, m_current->command.encoding);
    finish(CommandState::Replied, {}, now);
}

template <typename Offer> void CommandQueue::deliver(Offer offer, Micros at) {
    // A number proves whose answer it is. Without it an old command has the first right.
    if (m_current && m_matcher && m_current->prepared.numbered) {
        if (const std::optional<Bytes> reply = offer(*m_matcher)) {
            replied(*reply, at);
            return;
        }
    }
    for (auto late = m_late.begin(); late != m_late.end(); ++late) {
        if (const std::optional<Bytes> reply = offer(late->matcher)) {
            reportLate(late, *reply);
            next(at);
            return;
        }
    }
    if (m_current && m_matcher && !m_current->prepared.numbered) {
        if (const std::optional<Bytes> reply = offer(*m_matcher)) {
            replied(*reply, at);
        }
    }
}

void CommandQueue::deliverRaw(ByteView bytes, Micros at) {
    // The same order as in deliver(). One read may hold a late answer and then the new one, so
    // each command leaves the bytes before its own answer to the next in the row.
    if (m_current && m_matcher && m_current->prepared.numbered) {
        bytes = bytes.first(m_matcher->offerRaw(bytes, at));
    }
    for (Late& entry : m_late) {
        bytes = bytes.first(entry.matcher.offerRaw(bytes, at));
    }
    if (m_current && m_matcher && !m_current->prepared.numbered) {
        [[maybe_unused]] const std::size_t left = m_matcher->offerRaw(bytes, at);
    }
}

void CommandQueue::reportLate(const std::deque<Late>::iterator& entry, const Bytes& reply) {
    if (!reply.empty()) { // empty: the end of an answer whose beginning was shown already
        const Bytes beginning(reply.begin(), reply.begin() + static_cast<std::ptrdiff_t>(std::min(
                                                                 reply.size(), kLateShown)));
        m_owner.lateReply(entry->name, shown(beginning, entry->encoding), reply.size());
    }
    m_late.erase(entry);
}

void CommandQueue::received(const LogEntry& entry) {
    switch (entry.kind) {
    case LogKind::Sent:
        return;
    case LogKind::Packet:
        deliver([&](ReplyMatcher& matcher) { return matcher.offerPacket(entry.bytes); }, entry.at);
        return;
    case LogKind::Broken:
    case LogKind::Loose:
        // One read may hold answers to several commands: every line looks for its own.
        for (const Bytes& line : m_lines.feed(entry.bytes)) {
            deliver([&](const ReplyMatcher& matcher) { return matcher.offerLine(line); }, entry.at);
        }
        deliverRaw(entry.bytes, entry.at);
        return;
    }
}

void CommandQueue::tick(Micros now) {
    for (auto late = m_late.begin(); late != m_late.end(); ++late) {
        if (const std::optional<Bytes> reply = late->matcher.idle(now)) {
            reportLate(late, *reply);
            break;
        }
    }
    if (m_matcher) {
        if (const std::optional<Bytes> reply = m_matcher->idle(now)) {
            replied(*reply, now);
            return;
        }
    }
    if (m_current && m_current->record.state == CommandState::Sending &&
        now - m_sentAt >= m_current->command.timeout + kSettle) {
        m_current->record.state = CommandState::Failed;
        m_current->record.detail = Message(QT_TRANSLATE_NOOP(
            "Command", "The system did not take the bytes in time, so the connection was dropped"));
        m_owner.changed(m_current->record);
        m_current.reset();
        m_matcher.reset();
        // Not next(): these bytes and a new command could then leave together, and the device would
        // answer the old one first.
        m_owner.stuck();
        return;
    }
    if (m_current && m_current->record.state == CommandState::Waiting &&
        now - m_sentAt >= m_current->command.timeout) {
        // An answer that is too long and does not end: show its beginning and let the rest pass.
        const std::optional<Bytes> beginning = m_matcher->takeBeginning();
        rememberCurrent(beginning || !m_current->prepared.numbered, now);
        if (beginning) {
            replied(*beginning, now);
        } else {
            finish(CommandState::TimedOut,
                   Message(QT_TRANSLATE_NOOP("Command", "No answer in time")), now);
        }
        return;
    }
    next(now);
}

void CommandQueue::rememberCurrent(bool blocks, Micros now) {
    const Micros remember =
        blocks ? std::max<Micros>(kSettle, Micros(m_current->command.timeout)) : kRememberNumbered;
    // The same matcher goes on: a part of the answer may already be in it.
    m_late.push_back({m_current->record.name, *std::exchange(m_matcher, std::nullopt),
                      m_current->command.encoding, now + remember, blocks});
    if (m_late.size() > kMostLate) {
        m_late.pop_front();
    }
}

void CommandQueue::disconnected(Micros now) {
    if (m_current && m_current->record.state == CommandState::Waiting) {
        rememberCurrent(!m_current->prepared.numbered, now);
    }
    std::erase_if(m_late, [](const Late& entry) { return entry.matcher.swallows(); });
    for (Late& entry : m_late) {
        entry.matcher.startAgain();
    }
    m_lines.clear();
    std::deque<Item> waiting = std::exchange(m_waiting, {});
    if (m_current) {
        finish(CommandState::Failed, lostConnection(), now);
    }
    for (Item& item : waiting) {
        fail(item, lostConnection());
    }
}

} // namespace ds
