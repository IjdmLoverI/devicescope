// Sending commands and giving every answer to the right one.
#include "core/command_queue.h"
#include "engine/engine.h"

#include <QtTest>

using namespace ds;
using namespace std::chrono_literals;

namespace {

/// Plays the connection and writes down everything the queue says.
class Recorded final : public CommandQueue::Owner {
public:
    void transmit(std::uint64_t id, const Bytes& bytes) override {
        transmitted.push_back(toPrintable(bytes));
        lastId = id;
    }
    void changed(const CommandRecord& record) override { records[record.id] = record; }
    void lateReply(const std::string& commandName, const std::string& reply) override {
        late.push_back(commandName + "=" + reply);
    }

    std::vector<std::string> transmitted;
    std::map<std::uint64_t, CommandRecord> records;
    std::vector<std::string> late;
    std::uint64_t lastId = 0;
};

LogEntry text(const char* bytes, Micros at = 0ms) {
    const ByteView view = asBytes(bytes);
    return {at, LogKind::Loose, Bytes(view.begin(), view.end()), view.size()};
}

LogEntry raw(Bytes bytes, LogKind kind, Micros at = 0ms) {
    const std::size_t size = bytes.size();
    return {at, kind, std::move(bytes), size};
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
    void sendsOneAtATime();
    void lateReplyIsNotGivenToTheNextCommand();
    void silenceAfterTimeoutFreesTheQueue();
    void numberedCommandsDoNotWait();
    void numberIsComparedWhole();
    void lostConnectionFailsAll();
    void stuckWriteFails();
    void queueHasALimit();

    void simulatorAnswers();
    void simulatorLateAnswer();
    void notSentWithoutConnection();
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
    ReplyMatcher matcher(Command::Encoding::Text, Bytes{'O', 'K'});
    QVERIFY(!matcher.offer(text("NO\r\nO")));
    QVERIFY(!matcher.offer(raw({0xAA, 0x55}, LogKind::Packet))); // values go on in between
    QVERIFY(!matcher.offer(text("K 12")));
    const auto reply = matcher.offer(text(" done\r\nrest"));
    QVERIFY(reply.has_value());
    QCOMPARE(toPrintable(*reply), std::string("OK 12 done"));

    ReplyMatcher noisy(Command::Encoding::Text, Bytes{'O', 'K'});
    const auto cleaned = noisy.offer(text("\x02\x7F?OK\n"));
    QVERIFY(cleaned.has_value());
    QCOMPARE(toPrintable(*cleaned), std::string("OK"));

    ReplyMatcher any(Command::Encoding::Text, {});
    QVERIFY(!any.offer(raw({'x', '\n'}, LogKind::Packet)));
    QVERIFY(!any.offer(text("\r\n\r\n")));
    QVERIFY(any.offer(text("anything\n")).has_value());
}

void TestCommands::findsHexReplyBetweenPackets() {
    ReplyMatcher matcher(Command::Encoding::Hex, Bytes{0x01, 0x83});
    QVERIFY(!matcher.offer(raw({0x55, 0x01}, LogKind::Loose, 10ms)));
    QVERIFY(!matcher.offer(raw({0x83, 0x02}, LogKind::Loose, 20ms)));
    QVERIFY(!matcher.idle(50ms));
    QVERIFY(!matcher.offer(raw({0xC0}, LogKind::Loose, 55ms)));
    const auto reply = matcher.idle(100ms);
    QCOMPARE(reply.value_or(Bytes{}), (Bytes{0x01, 0x83, 0x02, 0xC0}));

    // A packet of the description may itself be the answer.
    ReplyMatcher packet(Command::Encoding::Hex, Bytes{0xAA, 0x55, 0x09});
    QVERIFY(!packet.offer(raw({0xAA, 0x55, 0x08}, LogKind::Packet)));
    QVERIFY(packet.offer(raw({0xAA, 0x55, 0x09}, LogKind::Packet)).has_value());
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
    queue.received(text("@1 again\n", 1200ms));
    QCOMPARE(owner.late, std::vector<std::string>{"@{id} GET=@1 again"});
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
    QVERIFY(!queue.busy());
}

void TestCommands::stuckWriteFails() {
    Recorded owner;
    CommandQueue queue(owner);
    queue.add(plain("X"), 1, 0, 0ms); // sent() never comes, for example because of flow control
    queue.tick(2999ms);
    QVERIFY(owner.records[1].state == CommandState::Sending);
    queue.tick(3000ms);
    QVERIFY(owner.records[1].state == CommandState::Failed);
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

QTEST_GUILESS_MAIN(TestCommands)
#include "tst_commands.moc"
