// Sending commands and giving every answer to the right one.
#include "core/command_queue.h"
#include "engine/engine.h"

#include <QTcpServer>
#include <QTcpSocket>
#include <QtTest>

using namespace ds;
using namespace std::chrono_literals;

namespace {

/// Plays the connection and writes down everything the queue says.
class Recorded final : public CommandQueue::Owner {
public:
    void transmit(std::uint64_t /*id*/, const Bytes& bytes) override {
        transmitted.push_back(toPrintable(bytes));
    }
    void changed(const CommandRecord& record) override { records[record.id] = record; }
    void lateReply(const std::string& commandName, const std::string& reply,
                   std::size_t size) override {
        late.push_back(commandName + "=" + reply);
        lateSize = size;
    }
    void stuck() override {
        ++timesStuck;
        queue->disconnected(0ms); // what the engine does by dropping the connection
    }

    std::vector<std::string> transmitted;
    std::map<std::uint64_t, CommandRecord> records;
    std::vector<std::string> late;
    std::size_t lateSize = 0;
    int timesStuck = 0;
    CommandQueue* queue = nullptr;
};

LogEntry text(const char* bytes, Micros at = 0ms) {
    const ByteView view = asBytes(bytes);
    return {at, LogKind::Loose, BrokenReason::Checksum, Bytes(view.begin(), view.end()),
            view.size()};
}

LogEntry raw(Bytes bytes, Micros at) {
    const std::size_t size = bytes.size();
    return {at, LogKind::Loose, BrokenReason::Checksum, std::move(bytes), size};
}

Command hex(const char* line, const char* reply = "") {
    return {.line = line,
            .encoding = Command::Encoding::Hex,
            .lineEnd = Command::LineEnd::None,
            .replyStart = reply,
            .timeout = 1000ms};
}

Command plain(const char* line, const char* reply = "") {
    return {.line = line, .replyStart = reply, .timeout = 1000ms};
}

} // namespace

class TestCommands : public QObject {
    Q_OBJECT

private slots:
    void preparesBytes_data();
    void preparesBytes();
    void reportsMistakes();
    void findsTextReplyInPieces();
    void findsHexReplyBetweenPackets();
    void everyLineFindsItsOwnCommand_data();
    void everyLineFindsItsOwnCommand();
    void sendsOneAtATime();
    void lateReplyIsNotGivenToTheNextCommand();
    void silenceAfterTimeoutFreesTheQueue();
    void numberedCommandsDoNotWait();
    void numberIsComparedWhole();
    void lostConnectionFailsAll();
    void lateAnswerIsKnownAfterAReconnect();
    void longHexAnswerStaysWithItsCommand();
    void endlessHexAnswerIsShownCut();
    void oneHexAnswerHasOneOwner_data();
    void oneHexAnswerHasOneOwner();
    void longLateAnswerIsReportedShort();
    void stuckWriteDropsTheConnection();
    void queueHasALimit();

    void simulatorAnswers();
    void simulatorLateAnswer();
    void notSentWithoutConnection();
    void longAnswer_data();
    void longAnswer();
    void silenceDoesNotBreakAWaitingCommand();
    void stuckBytesDoNotReachTheNextConnection();
    void stopEndsWaitingCommands();
};

void TestCommands::preparesBytes_data() {
    QTest::addColumn<QByteArray>("line");
    QTest::addColumn<bool>("hex");
    QTest::addColumn<int>("end");
    QTest::addColumn<QByteArray>("bytes");
    QTest::newRow("text") << QByteArray("GET") << false << 3 << QByteArray("GET\r\n");
    QTest::newRow("no end") << QByteArray("GET") << false << 0 << QByteArray("GET");
    QTest::newRow("cr") << QByteArray("GET") << false << 1 << QByteArray("GET\r");
    QTest::newRow("only end") << QByteArray("") << false << 2 << QByteArray("\n");
    QTest::newRow("number") << QByteArray("@{id} A {id}") << false << 0 << QByteArray("@7 A 7");
    QTest::newRow("hex") << QByteArray("01 ff") << true << 0 << QByteArray("\x01\xFF");
    QTest::newRow("hex number") << QByteArray("01 {id} 02") << true << 0
                                << QByteArray("\x01\x08\x02");
}

void TestCommands::preparesBytes() {
    QFETCH(QByteArray, line);
    QFETCH(bool, hex);
    QFETCH(int, end);
    QFETCH(QByteArray, bytes);
    const Command command{.line = line.toStdString(),
                          .encoding = hex ? Command::Encoding::Hex : Command::Encoding::Text,
                          .lineEnd = static_cast<Command::LineEnd>(end)};
    const auto prepared = prepareCommand(command, 7);
    QVERIFY(std::holds_alternative<PreparedCommand>(prepared));
    const Bytes& result = std::get<PreparedCommand>(prepared).bytes;
    QCOMPARE(QByteArray(reinterpret_cast<const char*>(result.data()),
                        static_cast<qsizetype>(result.size())),
             bytes);
}

void TestCommands::reportsMistakes() {
    const auto error = [](const Command& command) {
        const auto prepared = prepareCommand(command, 1);
        const auto* const message = std::get_if<Message>(&prepared);
        return message != nullptr ? message->english() : std::string();
    };
    QCOMPARE(error({.line = "zz", .encoding = Command::Encoding::Hex}),
             std::string("\"zz\" is not a row of hex bytes"));
    QCOMPARE(error({.line = "01", .encoding = Command::Encoding::Hex, .replyStart = "x"}),
             std::string("\"x\" is not a row of hex bytes"));
    QCOMPARE(error({.line = "", .lineEnd = Command::LineEnd::None}),
             std::string("There is nothing to send"));
    QCOMPARE(error({.line = std::string(2000, 'a')}),
             std::string("The line is longer than 1024 bytes"));
}

void TestCommands::findsTextReplyInPieces() {
    LineSplitter lines;
    QCOMPARE(lines.feed(asBytes("NO\r\nO")).size(), 1U);
    QVERIFY(lines.feed(asBytes("K 12")).empty());
    const std::vector<Bytes> more = lines.feed(asBytes(" done\r\n\r\nx\nrest"));
    QCOMPARE(more.size(), 2U); // empty lines are nothing
    QCOMPARE(toPrintable(more[0]), std::string("OK 12 done"));

    const ReplyMatcher matcher(Command::Encoding::Text, Bytes{'O', 'K'});
    QVERIFY(matcher.offerLine(asBytes("OK 12")).has_value());
    QVERIFY(!matcher.offerLine(asBytes("NO")).has_value());
    const auto cleaned = matcher.offerLine(asBytes("\x02\x7F?OK")); // noise before a good answer
    QCOMPARE(toPrintable(cleaned.value_or(Bytes{})), std::string("OK"));
    QVERIFY(ReplyMatcher(Command::Encoding::Text, {}).offerLine(asBytes("any")).has_value());
    QVERIFY(!ReplyMatcher(Command::Encoding::Text, {}).offerPacket(asBytes("x")).has_value());
}

void TestCommands::findsHexReplyBetweenPackets() {
    ReplyMatcher matcher(Command::Encoding::Hex, Bytes{0x01, 0x83});
    QCOMPARE(matcher.offerRaw(Bytes{0x55, 0x01}, 10ms), 2U); // not its bytes yet
    QCOMPARE(matcher.offerRaw(Bytes{0x83, 0x02}, 20ms), 0U);
    QVERIFY(!matcher.idle(50ms));
    QCOMPARE(matcher.offerRaw(Bytes{0xC0}, 55ms), 0U);
    const auto reply = matcher.idle(100ms);
    QCOMPARE(reply.value_or(Bytes{}), (Bytes{0x01, 0x83, 0x02, 0xC0}));

    // A packet of the description may itself be the answer.
    ReplyMatcher packet(Command::Encoding::Hex, Bytes{0xAA, 0x55, 0x09});
    QVERIFY(!packet.offerPacket(Bytes{0xAA, 0x55, 0x08}));
    QVERIFY(packet.offerPacket(Bytes{0xAA, 0x55, 0x09}).has_value());
}

void TestCommands::everyLineFindsItsOwnCommand_data() {
    QTest::addColumn<QStringList>("pieces");
    QTest::newRow("both in one read") << QStringList{"@1 old\r\nPONG\r\n"};
    QTest::newRow("cut in the middle") << QStringList{"@1 o", "ld\r\n", "PONG\r\n"};
    QTest::newRow("byte by byte") << QStringList{"@1 old\r", "\nP", "O", "NG", "\r", "\n"};
}

void TestCommands::everyLineFindsItsOwnCommand() {
    QFETCH(QStringList, pieces);
    Recorded owner;
    CommandQueue queue(owner);
    queue.add(plain("@{id} GET", "@{id} "), 1, 0, 0ms);
    queue.sent(1, 0ms);
    queue.tick(1000ms); // a numbered command that did not get its answer in time
    queue.add(plain("PING"), 2, 0, 1000ms);
    queue.sent(2, 1000ms);
    for (const QString& piece : pieces) {
        queue.received(text(piece.toLatin1().constData(), 1100ms));
    }
    QCOMPARE(owner.late, std::vector<std::string>{"@{id} GET=@1 old"});
    QVERIFY(owner.records[2].state == CommandState::Replied);
    QCOMPARE(owner.records[2].reply, std::string("PONG"));
}

void TestCommands::sendsOneAtATime() {
    Recorded owner;
    CommandQueue queue(owner);
    queue.add(plain("A", "A"), 1, 0, 0ms);
    queue.add(plain("B", "B"), 2, 0, 0ms);
    QCOMPARE(owner.transmitted, std::vector<std::string>{"A.."});
    QVERIFY(owner.records[1].state == CommandState::Sending);
    QVERIFY(owner.records[2].state == CommandState::Queued);
    queue.sent(1, 5ms);
    QVERIFY(owner.records[1].state == CommandState::Waiting);
    queue.received(text("A ok\n", 25ms));
    QVERIFY(owner.records[1].state == CommandState::Replied);
    QCOMPARE(owner.records[1].reply, std::string("A ok"));
    QVERIFY(owner.records[1].took == 20ms);
    QCOMPARE(owner.transmitted.size(), 2U);
    // A fast device answers before the system says that everything is sent.
    queue.received(text("B ok\n", 30ms));
    QVERIFY(owner.records[2].state == CommandState::Replied);
    queue.sent(2, 31ms);
    QVERIFY(owner.records[2].state == CommandState::Replied);
}

void TestCommands::lateReplyIsNotGivenToTheNextCommand() {
    Recorded owner;
    CommandQueue queue(owner);
    queue.add(plain("slow"), 1, 0, 0ms);
    queue.sent(1, 0ms);
    queue.tick(999ms);
    QVERIFY(owner.records[1].state == CommandState::Waiting);
    queue.tick(1000ms);
    QVERIFY(owner.records[1].state == CommandState::TimedOut);

    queue.add(plain("fast"), 2, 0, 1100ms);
    QCOMPARE(owner.transmitted.size(), 1U); // held back
    QVERIFY(!owner.records[2].detail.empty());
    queue.received(text("answer to slow\n", 1500ms));
    QCOMPARE(owner.late, std::vector<std::string>{"slow=answer to slow"});
    QVERIFY(owner.records[1].state == CommandState::TimedOut);
    QCOMPARE(owner.transmitted.size(), 2U); // and now it goes at once
    queue.sent(2, 1500ms);
    queue.received(text("answer to fast\n", 1600ms));
    QCOMPARE(owner.records[2].reply, std::string("answer to fast"));
}

void TestCommands::silenceAfterTimeoutFreesTheQueue() {
    Recorded owner;
    CommandQueue queue(owner);
    queue.add(plain("lost"), 1, 0, 0ms);
    queue.sent(1, 0ms);
    queue.tick(1000ms);
    queue.add(plain("next"), 2, 0, 1000ms);
    queue.tick(2900ms);
    QCOMPARE(owner.transmitted.size(), 1U);
    queue.tick(3000ms);
    QCOMPARE(owner.transmitted.size(), 2U);
    queue.sent(2, 3000ms);
    queue.received(text("ok\n", 3010ms));
    QCOMPARE(owner.records[2].reply, std::string("ok"));
    QVERIFY(owner.late.empty());
}

void TestCommands::numberedCommandsDoNotWait() {
    Recorded owner;
    CommandQueue queue(owner);
    queue.add(plain("@{id} GET", "@{id} "), 1, 0, 0ms);
    queue.sent(1, 0ms);
    queue.tick(1000ms);
    queue.add(plain("@{id} GET", "@{id} "), 2, 0, 1000ms);
    QCOMPARE(owner.transmitted.size(), 2U); // no need to wait
    queue.sent(2, 1000ms);
    queue.received(text("@1 old\n@2 new\n", 1100ms));
    QCOMPARE(owner.records[2].reply, std::string("@2 new"));
    QVERIFY(owner.records[1].state == CommandState::TimedOut);
    QCOMPARE(owner.late, std::vector<std::string>{"@{id} GET=@1 old"});
}

void TestCommands::numberIsComparedWhole() {
    Recorded owner;
    CommandQueue queue(owner);
    queue.add(plain("GET {id}", "OK {id}"), 1, 0, 0ms);
    queue.sent(1, 0ms);
    queue.received(text("OK 12\n", 10ms));
    QVERIFY(owner.records[1].state == CommandState::Waiting);
    queue.received(text("OK 1\n", 20ms));
    QVERIFY(owner.records[1].state == CommandState::Replied);
}

void TestCommands::lostConnectionFailsAll() {
    Recorded owner;
    CommandQueue queue(owner);
    for (std::uint64_t id = 1; id <= 3; ++id) {
        queue.add(plain("X"), id, 0, 0ms);
    }
    queue.sent(1, 0ms);
    queue.disconnected(10ms);
    for (std::uint64_t id = 1; id <= 3; ++id) {
        QVERIFY(owner.records[id].state == CommandState::Failed);
    }
    QCOMPARE(owner.transmitted.size(), 1U); // nothing is sent into a new connection by itself
    QVERIFY(queue.busy());                  // the device has the first one and may still answer
    queue.tick(2010ms);
    QVERIFY(!queue.busy());
}

/// Opening a serial port again does not stop the device from answering.
void TestCommands::lateAnswerIsKnownAfterAReconnect() {
    Recorded owner;
    CommandQueue queue(owner);
    Command slow = plain("A");
    slow.timeout = 10s;
    queue.add(slow, 1, 0, 0ms);
    queue.sent(1, 0ms);
    queue.tick(10s);
    QVERIFY(owner.records[1].state == CommandState::TimedOut);
    QVERIFY(queue.expectsReply()); // so the limit of silence does not cut the connection
    queue.received(text("val", 14s));
    queue.disconnected(15s);
    queue.add(plain("B"), 2, 0, 15'600ms);
    QCOMPARE(owner.transmitted.size(), 1U);
    queue.received(text("value of A\n", 16s));
    QCOMPARE(owner.late, std::vector<std::string>{"A=value of A"});
    QCOMPARE(owner.transmitted.size(), 2U);
    queue.sent(2, 16s);
    queue.received(text("value of B\n", 17s));
    QCOMPARE(owner.records[2].reply, std::string("value of B"));

    // The same for a command that was still waiting when the connection broke.
    queue.add(plain("C"), 3, 0, 20s);
    queue.sent(3, 20s);
    queue.disconnected(20'500ms);
    QVERIFY(owner.records[3].state == CommandState::Failed);
    queue.add(plain("D"), 4, 0, 21s);
    queue.received(text("value of C\n", 21'100ms));
    QCOMPARE(owner.late.back(), std::string("C=value of C"));
    QVERIFY(owner.records[4].state == CommandState::Sending);
}

/// 20 KB in pieces: the end of the first answer is not the answer to the second command.
void TestCommands::longHexAnswerStaysWithItsCommand() {
    Recorded owner;
    CommandQueue queue(owner);
    queue.add(hex("01"), 1, 0, 0ms);
    queue.add(hex("02"), 2, 0, 0ms);
    queue.sent(1, 0ms);
    Micros at = 10ms;
    for (int i = 0; i < 20; ++i, at += 1ms) {
        queue.received(raw(Bytes(1024, 0x11), at));
        queue.tick(at);
        QCOMPARE(owner.transmitted.size(), 1U);
    }
    queue.tick(at + 50ms);
    QVERIFY(owner.records[1].state == CommandState::Replied);
    QVERIFY(owner.records[1].reply.ends_with("11 11 (cut)"));
    QCOMPARE(owner.transmitted.size(), 2U);
    queue.sent(2, at + 50ms);
    queue.received(raw({0x22}, at + 60ms));
    queue.tick(at + 110ms);
    QCOMPARE(owner.records[2].reply, std::string("22"));
}

/// The device never pauses, so there is no end of the answer to wait for.
void TestCommands::endlessHexAnswerIsShownCut() {
    Recorded owner;
    CommandQueue queue(owner);
    queue.add(hex("01"), 1, 0, 0ms);
    queue.add(hex("02"), 2, 0, 0ms);
    queue.sent(1, 0ms);
    Micros at = 0ms;
    for (; at < 1500ms; at += 10ms) {
        queue.received(raw(Bytes(1024, 0x11), at));
        queue.tick(at);
    }
    QVERIFY(owner.records[1].state == CommandState::Replied); // and not "no answer in time"
    QVERIFY(owner.records[1].reply.ends_with("(cut)"));
    QCOMPARE(owner.transmitted.size(), 1U); // the rest still flows
    queue.tick(at + 50ms);
    QCOMPARE(owner.transmitted.size(), 2U);
    QVERIFY(owner.late.empty()); // the rest is not reported as one more answer
}

void TestCommands::oneHexAnswerHasOneOwner_data() {
    QTest::addColumn<QByteArray>("received");
    QTest::addColumn<QByteArray>("late");
    QTest::newRow("only the new answer") << QByteArray::fromHex("0103AA") << QByteArray();
    QTest::newRow("the late one before it")
        << QByteArray::fromHex("7788 0103AA") << QByteArray("01=77 88");
}

void TestCommands::oneHexAnswerHasOneOwner() {
    QFETCH(QByteArray, received);
    QFETCH(QByteArray, late);
    Recorded owner;
    CommandQueue queue(owner);
    queue.add(hex("01"), 1, 0, 0ms);
    queue.sent(1, 0ms);
    queue.tick(1000ms);                                 // without a number and without an answer
    queue.add(hex("05 {id}", "01 {id}"), 2, 0, 1100ms); // the number of the second command is 3
    queue.sent(2, 1100ms);
    queue.received(raw(Bytes(received.begin(), received.end()), 1200ms));
    queue.tick(1250ms);
    queue.tick(1300ms);
    QCOMPARE(owner.records[2].reply, std::string("01 03 AA"));
    std::string reported;
    for (const std::string& item : owner.late) {
        reported += item;
    }
    QCOMPARE(reported, late.toStdString());
}

void TestCommands::longLateAnswerIsReportedShort() {
    Recorded owner;
    CommandQueue queue(owner);
    queue.add(hex("01"), 1, 0, 0ms);
    queue.sent(1, 0ms);
    queue.tick(1000ms);
    queue.received(raw(Bytes(12'000, 0xAB), 1010ms));
    queue.tick(1100ms);
    QCOMPARE(owner.lateSize, 12'000U);
    QCOMPARE(owner.late.back().size(),
             std::string("01=").size() + 3 * CommandQueue::kLateShown - 1);
}

void TestCommands::stuckWriteDropsTheConnection() {
    Recorded owner;
    CommandQueue queue(owner);
    owner.queue = &queue;
    queue.add(plain("A"), 1, 0, 0ms); // sent() never comes, for example because of flow control
    queue.add(plain("B"), 2, 0, 0ms);
    queue.tick(2999ms);
    QVERIFY(owner.records[1].state == CommandState::Sending);
    queue.tick(3000ms);
    QVERIFY(owner.records[1].state == CommandState::Failed);
    // The bytes of A are still in the port. If B followed them, it would get the answer to A.
    QCOMPARE(owner.timesStuck, 1);
    QCOMPARE(owner.transmitted.size(), 1U);
    QVERIFY(owner.records[2].state == CommandState::Failed);
    QVERIFY(!queue.busy());
}

void TestCommands::queueHasALimit() {
    Recorded owner;
    CommandQueue queue(owner);
    const std::uint64_t most = CommandQueue::kLargest + 1; // and one is on its way
    for (std::uint64_t id = 1; id <= most + 1; ++id) {
        queue.add(plain("X"), id, 0, 0ms);
    }
    QVERIFY(owner.records[most].state == CommandState::Queued);
    QVERIFY(owner.records[most + 1].state == CommandState::Failed);
}

namespace {

PacketFormat weather() {
    return std::get<PacketFormat>(
        loadPacketFormat(std::filesystem::path(DS_FORMATS_DIR) / "weather-station.json"));
}

CommandState lastState(const Engine& engine) {
    const auto commands = engine.store()->commands();
    return commands.empty() ? CommandState::Queued : commands.back().state;
}

} // namespace

void TestCommands::simulatorAnswers() {
    Engine engine;
    engine.start(SimulatorSettings{.device = {.packetsPerSecond = 200}}, weather(), {});
    QTRY_VERIFY(engine.store()->status().counters.good > 3);
    engine.send({.name = "Ping", .line = "@{id} PING", .replyStart = "@{id} PONG"});
    QTRY_VERIFY(lastState(engine) == CommandState::Replied);
    QCOMPARE(engine.store()->commands().back().reply, std::string("@1 PONG"));
    // The line and the answer are in the raw log too.
    const auto log = engine.store()->logAfter(0, 100'000);
    QVERIFY(std::ranges::any_of(log, [](const NumberedLogEntry& item) {
        return item.entry.kind == LogKind::Sent && toPrintable(item.entry.bytes) == "@1 PING..";
    }));
    engine.send({.line = "RATE 100", .wantsReply = false});
    QTRY_VERIFY(lastState(engine) == CommandState::Sent);
}

void TestCommands::simulatorLateAnswer() {
    Engine engine;
    engine.start(SimulatorSettings{.device = {.packetsPerSecond = 50}}, weather(), {});
    QTRY_VERIFY(engine.store()->status().state == LinkState::Connected);
    engine.send({.line = "SLOW", .timeout = 1500ms}); // it answers after three seconds
    QTRY_VERIFY(lastState(engine) == CommandState::TimedOut);
    engine.send({.line = "PING"});
    QTRY_VERIFY_WITH_TIMEOUT(lastState(engine) == CommandState::Replied, 6000);
    QCOMPARE(engine.store()->commands().back().reply, std::string("PONG"));
    const auto events = engine.store()->eventsAfter(0);
    QCOMPARE(events.back().event.message.english(),
             std::string("A late answer to \"SLOW\" was not used: SLOW DONE"));
}

void TestCommands::notSentWithoutConnection() {
    SimulatorSettings settings;
    settings.disconnectAfter = 20ms;
    LinkPolicy policy;
    policy.firstPause = 10s;
    Engine engine;
    engine.start(settings, weather(), policy);
    QTRY_VERIFY(engine.store()->status().state == LinkState::Waiting);
    engine.send({.line = "PING"});
    QTRY_VERIFY(lastState(engine) == CommandState::Failed);
    QCOMPARE(engine.store()->commands().back().detail.english(),
             std::string("Not sent: there is no connection"));
}

namespace {

/// A TCP device that speaks only when the test tells it.
class Device {
public:
    Device() { m_server.listen(QHostAddress::LocalHost); }
    [[nodiscard]] TcpSettings settings() const {
        return {QStringLiteral("127.0.0.1"), m_server.serverPort()};
    }
    /// Waits until the program connects.
    bool connected() {
        if (!QTest::qWaitFor([this] { return m_server.hasPendingConnections(); }, 5000)) {
            return false;
        }
        m_socket = m_server.nextPendingConnection();
        return true;
    }
    [[nodiscard]] bool waitsForMore() const { return m_server.hasPendingConnections(); }
    [[nodiscard]] QTcpSocket& socket() { return *m_socket; }

private:
    QTcpServer m_server;
    QTcpSocket* m_socket = nullptr;
};

} // namespace

void TestCommands::longAnswer_data() {
    QTest::addColumn<int>("length");
    QTest::addColumn<int>("cut");
    QTest::newRow("in one read") << 300 << 0;
    QTest::newRow("in two reads") << 300 << 150;
    QTest::newRow("much longer") << 5000 << 0;
}

/// The raw log shows only the beginning of a long entry; the search for the answer sees all of it.
void TestCommands::longAnswer() {
    QFETCH(int, length);
    QFETCH(int, cut);
    Device device;
    Engine engine;
    engine.start(device.settings(), weather(), {});
    QVERIFY(device.connected());
    QTRY_VERIFY(engine.store()->status().state == LinkState::Connected);
    engine.send({.line = "INFO", .timeout = 3000ms});
    QTRY_COMPARE(device.socket().bytesAvailable(), 6);
    const QByteArray answer = QByteArray(length, 'a') + "\r\n";
    if (cut > 0) {
        device.socket().write(answer.left(cut));
        device.socket().flush();
        QTest::qWait(60);
    }
    device.socket().write(answer.mid(cut));
    QTRY_VERIFY(lastState(engine) == CommandState::Replied);
    QCOMPARE(engine.store()->commands().back().reply,
             std::string(static_cast<size_t>(length), 'a'));
}

void TestCommands::silenceDoesNotBreakAWaitingCommand() {
    Device device;
    LinkPolicy policy;
    policy.silenceLimit = 300ms;
    Engine engine;
    engine.start(device.settings(), weather(), policy);
    QVERIFY(device.connected());
    QTRY_VERIFY(engine.store()->status().state == LinkState::Connected);
    engine.send({.line = "CALIBRATE", .timeout = 5000ms});
    QTRY_VERIFY(device.socket().bytesAvailable() > 0);
    QTest::qWait(1000); // three times the limit of silence
    QVERIFY(lastState(engine) == CommandState::Waiting);
    QVERIFY(!device.waitsForMore());
    device.socket().write("DONE\n");
    QTRY_VERIFY(lastState(engine) == CommandState::Replied);
    // And when nobody waits for anything, the limit works again.
    QVERIFY(device.connected());
}

namespace {

/// A port that takes no bytes, like RTS/CTS held by the device. It remembers what it was given.
class HeldSource final : public Source {
public:
    struct Log {
        int opened = 0;
        QList<QByteArray> written;
    };
    HeldSource(std::shared_ptr<Log> log, std::shared_ptr<std::mutex> mutex)
        : m_log(std::move(log)), m_mutex(std::move(mutex)) {}
    void open() override {
        {
            const std::scoped_lock lock(*m_mutex);
            m_first = ++m_log->opened == 1;
        }
        emit opened();
    }
    void close() override {}

private:
    bool writeBytes(const QByteArray& bytes) override {
        {
            const std::scoped_lock lock(*m_mutex);
            m_log->written += bytes;
        }
        if (!m_first) { // the second connection works and answers at once
            QMetaObject::invokeMethod(
                this,
                [this, bytes] {
                    bytesWritten(bytes.size());
                    emit received("value of " + bytes);
                },
                Qt::QueuedConnection);
        }
        return true;
    }
    std::shared_ptr<Log> m_log;
    std::shared_ptr<std::mutex> m_mutex;
    bool m_first = false;
};

} // namespace

void TestCommands::stuckBytesDoNotReachTheNextConnection() {
    const auto log = std::make_shared<HeldSource::Log>();
    const auto mutex = std::make_shared<std::mutex>();
    LinkPolicy policy;
    policy.silenceLimit = 0ms;
    policy.firstPause = 20ms;
    Engine engine;
    engine.start([log, mutex] { return std::make_unique<HeldSource>(log, mutex); }, weather(),
                 policy, QStringLiteral("held"), 0);
    QTRY_VERIFY(engine.store()->status().state == LinkState::Connected);
    engine.send({.line = "A", .timeout = 100ms});
    QTRY_VERIFY(lastState(engine) == CommandState::Failed);
    const auto opened = [&] {
        const std::scoped_lock lock(*mutex);
        return log->opened;
    };
    QTRY_COMPARE(opened(), 2); // the old connection went away together with the bytes of A
    QTRY_VERIFY(engine.store()->status().state == LinkState::Connected);
    engine.send({.line = "B", .timeout = 2000ms});
    QTRY_VERIFY(lastState(engine) == CommandState::Replied);
    QCOMPARE(engine.store()->commands().back().reply, std::string("value of B"));
}

void TestCommands::stopEndsWaitingCommands() {
    Device device;
    Engine engine;
    engine.start(device.settings(), weather(), {});
    QVERIFY(device.connected());
    QTRY_VERIFY(engine.store()->status().state == LinkState::Connected);
    engine.send({.line = "PING", .timeout = 30'000ms});
    engine.send({.line = "NEXT"});
    QTRY_COMPARE(engine.store()->commands().size(), 2U);
    QTRY_VERIFY(engine.store()->commands().front().state == CommandState::Waiting);
    engine.stop();
    for (const CommandRecord& record : engine.store()->commands()) {
        QVERIFY(record.state == CommandState::Failed);
        QCOMPARE(record.detail.english(), std::string("The session was stopped"));
    }
    QTest::qWait(100); // the thread that ends does not change it any more
    QCOMPARE(engine.store()->commands().front().detail.english(),
             std::string("The session was stopped"));
}

QTEST_GUILESS_MAIN(TestCommands)
#include "tst_commands.moc"
