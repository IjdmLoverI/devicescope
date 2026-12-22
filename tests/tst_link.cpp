// Connecting, silence, pauses and stopping, with a fake source and with real sockets.
#include "engine/engine.h"
#include "engine/network_sources.h"

#include <QNetworkDatagram>
#include <QTcpServer>
#include <QtTest>

#include <semaphore>

#if defined(DS_WITH_SERIAL) && defined(Q_OS_LINUX)
#include <pty.h>
#include <unistd.h>
#endif

using namespace ds;
using namespace std::chrono_literals;

namespace {

/// A source that does what the test tells it.
class FakeSource final : public Source {
public:
    struct Log {
        int made = 0;
        int alive = 0;
        int mostAlive = 0;
        FakeSource* last = nullptr;
    };

    explicit FakeSource(Log& log, bool answers = true) : m_log(log), m_answers(answers) {
        ++m_log.made;
        m_log.mostAlive = std::max(m_log.mostAlive, ++m_log.alive);
        m_log.last = this;
    }
    void open() override {
        if (m_answers) {
            emit opened();
        }
    }
    void close() override { --m_log.alive; }
    void give(const QByteArray& bytes) { emit received(bytes); }
    void breakDown() { fail(Message("broken")); }
    void take(qint64 count) { bytesWritten(count); }

private:
    bool writeBytes(const QByteArray& /*bytes*/) override { return true; }
    Log& m_log;
    bool m_answers;
};

struct State {
    LinkState state;
    std::string detail;
    std::chrono::milliseconds pause;
};

/// A link together with everything it said.
struct Watched {
    explicit Watched(SourceFactory factory, LinkPolicy policy) : link(std::move(factory), policy) {
        QObject::connect(&link, &Link::stateChanged, &link,
                         [this](LinkState state, const Message& detail, int /*attempt*/,
                                std::chrono::milliseconds pause) {
                             states.push_back({state, detail.english(), pause});
                         });
        QObject::connect(&link, &Link::received, &link,
                         [this](const QByteArray& bytes) { data += bytes; });
        QObject::connect(&link, &Link::sent, &link, [this](quint64 id) { sent.push_back(id); });
        QObject::connect(&link, &Link::notSent, &link,
                         [this](quint64 id) { notSent.push_back(id); });
    }
    [[nodiscard]] LinkState state() const {
        return states.empty() ? LinkState::Stopped : states.back().state;
    }
    [[nodiscard]] int count(LinkState wanted) const {
        return static_cast<int>(std::ranges::count(states, wanted, &State::state));
    }
    [[nodiscard]] bool said(const std::string& detail) const {
        return std::ranges::find(states, detail, &State::detail) != states.end();
    }

    // The link is the last member: its destructor still reports to the others.
    std::vector<State> states;
    QByteArray data;
    std::vector<quint64> sent;
    std::vector<quint64> notSent;
    Link link;
};

constexpr LinkPolicy kFast{.connectTimeout = 3s,
                           .silenceLimit = 200ms,
                           .reopenWhenSilent = true,
                           .firstPause = 20ms,
                           .longestPause = 100ms};

PacketFormat weather() {
    return std::get<PacketFormat>(
        loadPacketFormat(std::filesystem::path(DS_FORMATS_DIR) / "weather-station.json"));
}

SourceFactory tcpTo(const QTcpServer& server) {
    return sourceFactory(TcpSettings{QStringLiteral("127.0.0.1"), server.serverPort()}, weather());
}

} // namespace

class TestLink : public QObject {
    Q_OBJECT

private slots:
    void givesUpAttemptWithoutAnswer();
    void pausesGrowUntilDataComes();
    void silentConnectionIsOpenedAgain();
    void silenceMayBeOnlyShown();
    void slowDeviceIsNotReconnected_data();
    void slowDeviceIsNotReconnected();
    void stopWorksInEveryState();
    void reportsSentOnlyWhenTaken();
    void unsentBytesAreReported();

    void tcpReceivesAndSends();
    void tcpComesBackAfterTheServerRestarts();
    void tcpHalfDeadPeerIsNoticed();
    void tcpRefused();
    void tcpClosesWithDataInFlight();
    void udpReceivesAndAnswers();
    void udpRejectsBadAddress();
    void missingSerialPort();
    void serialOverPseudoTerminal();

    void stuckDriverDoesNotBlock();
    void simulatorFaults_data();
    void simulatorFaults();
    void startAndStopManyTimes();
};

void TestLink::givesUpAttemptWithoutAnswer() {
    FakeSource::Log log;
    LinkPolicy policy = kFast;
    policy.connectTimeout = 100ms;
    Watched watched([&log] { return std::make_unique<FakeSource>(log, false); }, policy);
    watched.link.start();
    QCOMPARE(watched.state(), LinkState::Connecting);
    QTRY_VERIFY_WITH_TIMEOUT(log.made >= 3, 3000);
    QCOMPARE(log.mostAlive, 1); // never two attempts at once
    QCOMPARE(watched.states[1].detail, std::string("No answer to the connection request"));
}

void TestLink::pausesGrowUntilDataComes() {
    FakeSource::Log log;
    Watched watched([&log] { return std::make_unique<FakeSource>(log); }, kFast);
    watched.link.start();
    // A peer that accepts and closes at once must not be called without a pause.
    for (int i = 1; i <= 4; ++i) {
        QTRY_COMPARE(watched.count(LinkState::Connected), i);
        log.last->breakDown();
    }
    std::vector<std::chrono::milliseconds> pauses;
    for (const State& state : watched.states) {
        if (state.state == LinkState::Waiting) {
            pauses.push_back(state.pause);
        }
    }
    QVERIFY(pauses == (std::vector<std::chrono::milliseconds>{20ms, 40ms, 80ms, 100ms}));

    QTRY_COMPARE(watched.count(LinkState::Connected), 5);
    log.last->give("x");
    log.last->breakDown();
    QVERIFY(watched.states.back().pause == 20ms);
    QCOMPARE(log.mostAlive, 1);
}

void TestLink::silentConnectionIsOpenedAgain() {
    FakeSource::Log log;
    Watched watched([&log] { return std::make_unique<FakeSource>(log); }, kFast);
    watched.link.start();
    log.last->give("x");
    QTRY_COMPARE_WITH_TIMEOUT(log.made, 2, 2000);
    QVERIFY(watched.said("No data for 0.2 s"));
    QCOMPARE(log.mostAlive, 1);
}

void TestLink::silenceMayBeOnlyShown() {
    FakeSource::Log log;
    LinkPolicy policy = kFast;
    policy.reopenWhenSilent = false;
    Watched watched([&log] { return std::make_unique<FakeSource>(log); }, policy);
    watched.link.start();
    QTRY_COMPARE(watched.state(), LinkState::Silent);
    log.last->give("x");
    QCOMPARE(watched.state(), LinkState::Connected);
    QCOMPARE(log.made, 1);
}

void TestLink::slowDeviceIsNotReconnected_data() {
    QTest::addColumn<int>("limit");
    QTest::addColumn<int>("interval");
    // Many devices speak rarely, or only when asked. The limit is a setting of the connection.
    QTest::newRow("limit above the interval") << 1200 << 300;
    QTest::newRow("no limit") << 0 << 700;
}

void TestLink::slowDeviceIsNotReconnected() {
    QFETCH(int, limit);
    QFETCH(int, interval);
    QTcpServer server;
    QVERIFY(server.listen(QHostAddress::LocalHost));
    LinkPolicy policy = kFast;
    policy.silenceLimit = std::chrono::milliseconds(limit);
    Watched watched(tcpTo(server), policy);
    watched.link.start();
    QTRY_VERIFY(server.hasPendingConnections());
    QTcpSocket* const device = server.nextPendingConnection();
    for (int i = 0; i < 4; ++i) {
        QTest::qWait(interval);
        device->write("x");
    }
    QTRY_COMPARE(watched.data, QByteArray("xxxx"));
    QCOMPARE(watched.count(LinkState::Connected), 1);
    QCOMPARE(watched.count(LinkState::Waiting), 0);
    QVERIFY(!server.hasPendingConnections());
}

void TestLink::stopWorksInEveryState() {
    FakeSource::Log log;
    bool answers = false;
    Watched watched([&] { return std::make_unique<FakeSource>(log, answers); }, kFast);

    watched.link.start(); // connecting
    watched.link.stop();
    QCOMPARE(watched.state(), LinkState::Stopped);

    answers = true;
    watched.link.start(); // connected
    QCOMPARE(watched.state(), LinkState::Connected);
    watched.link.stop();

    watched.link.start(); // waiting
    log.last->breakDown();
    QCOMPARE(watched.state(), LinkState::Waiting);
    watched.link.stop();

    const int made = log.made;
    QTest::qWait(300); // no timer wakes up after a stop
    QCOMPARE(log.made, made);
    QCOMPARE(watched.state(), LinkState::Stopped);
    QCOMPARE(log.alive, 0);
}

void TestLink::reportsSentOnlyWhenTaken() {
    FakeSource::Log log;
    Watched watched([&log] { return std::make_unique<FakeSource>(log); }, kFast);
    watched.link.start();
    watched.link.send(1, "12345");
    watched.link.send(2, "678");
    QVERIFY(watched.sent.empty());
    log.last->take(4);
    QVERIFY(watched.sent.empty());
    log.last->take(2); // the end of the first and the start of the second
    QCOMPARE(watched.sent, std::vector<quint64>{1});
    log.last->take(2);
    QCOMPARE(watched.sent, (std::vector<quint64>{1, 2}));
}

void TestLink::unsentBytesAreReported() {
    FakeSource::Log log;
    Watched watched([&log] { return std::make_unique<FakeSource>(log); }, kFast);
    watched.link.send(1, "too early");
    watched.link.start();
    watched.link.send(2, "abc");
    log.last->take(2); // a part is not enough
    log.last->breakDown();
    watched.link.send(3, "too late");
    QCOMPARE(watched.notSent, (std::vector<quint64>{1, 2, 3}));
    QVERIFY(watched.sent.empty());
}

void TestLink::tcpReceivesAndSends() {
    QTcpServer server;
    QVERIFY(server.listen(QHostAddress::LocalHost));
    Watched watched(tcpTo(server), kFast);
    watched.link.start();
    QTRY_VERIFY(server.hasPendingConnections());
    QTcpSocket* const peer = server.nextPendingConnection();
    peer->write("hello");
    QTRY_COMPARE(watched.data, QByteArray("hello"));
    watched.link.send(7, "command");
    QTRY_COMPARE(peer->bytesAvailable(), 7);
    QTRY_COMPARE(watched.sent, std::vector<quint64>{7});
}

void TestLink::tcpComesBackAfterTheServerRestarts() {
    auto server = std::make_unique<QTcpServer>();
    QVERIFY(server->listen(QHostAddress::LocalHost));
    const quint16 port = server->serverPort();
    Watched watched(tcpTo(*server), kFast);
    watched.link.start();
    QTRY_VERIFY(server->hasPendingConnections());
    QTcpSocket* const peer = server->nextPendingConnection();
    peer->write("last words");
    peer->disconnectFromHost();
    server->close();
    // The bytes right before the end are not lost.
    QTRY_COMPARE(watched.data, QByteArray("last words"));
    QTRY_VERIFY(watched.said("The other side closed the connection"));
    QTest::qWait(150);

    QTcpServer again;
    QTRY_VERIFY(again.isListening() || again.listen(QHostAddress::LocalHost, port));
    QTRY_VERIFY_WITH_TIMEOUT(again.hasPendingConnections(), 10'000);
    again.nextPendingConnection()->write("!");
    QTRY_COMPARE(watched.data, QByteArray("last words!"));
}

void TestLink::tcpHalfDeadPeerIsNoticed() {
    // The peer keeps the connection open and says nothing: there is no error to wait for.
    QTcpServer server;
    QVERIFY(server.listen(QHostAddress::LocalHost));
    Watched watched(tcpTo(server), kFast);
    watched.link.start();
    QTRY_VERIFY(server.hasPendingConnections());
    server.nextPendingConnection()->write("data");
    QTRY_COMPARE(watched.data, QByteArray("data"));
    QTRY_VERIFY_WITH_TIMEOUT(server.hasPendingConnections(), 3000);
    server.nextPendingConnection()->write("fresh");
    QTRY_COMPARE(watched.data, QByteArray("datafresh"));
}

void TestLink::tcpRefused() {
    SourceFactory factory;
    {
        QTcpServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost));
        factory = tcpTo(server);
    }
    LinkPolicy policy = kFast;
    policy.connectTimeout = 5s; // Windows repeats a refused connection for two seconds
    Watched watched(factory, policy);
    watched.link.start();
    QTRY_VERIFY_WITH_TIMEOUT(watched.count(LinkState::Waiting) >= 2, 12'000);
    QCOMPARE(watched.count(LinkState::Connected), 0);
}

void TestLink::tcpClosesWithDataInFlight() {
    QTcpServer server;
    QVERIFY(server.listen(QHostAddress::LocalHost));
    LinkPolicy policy = kFast;
    policy.silenceLimit = 0ms;
    Watched watched(tcpTo(server), policy);
    watched.link.start();
    QTRY_VERIFY(server.hasPendingConnections());
    server.nextPendingConnection()->setReadBufferSize(1); // this peer does not read
    QTRY_COMPARE(watched.state(), LinkState::Connected);
    for (const quint64 id : {1U, 2U, 3U}) { // Windows takes the first one whole, whatever its size
        watched.link.send(id, QByteArray(20 * 1024 * 1024, 'x'));
    }
    QTest::qWait(50);
    QVERIFY(watched.sent.size() < 3);
    QVERIFY(watched.notSent.empty());
    QElapsedTimer timer;
    timer.start();
    watched.link.stop();
    QVERIFY(timer.elapsed() < 500);
    // Every one of them has exactly one answer.
    QCOMPARE(watched.sent.size() + watched.notSent.size(), 3U);
    QCOMPARE(watched.notSent.back(), 3U);
}

void TestLink::udpReceivesAndAnswers() {
    UdpSource source(UdpSettings{});
    QByteArray data;
    std::vector<quint64> sent;
    std::vector<quint64> notSent;
    connect(&source, &Source::notSent, this, [&](quint64 id) { notSent.push_back(id); });
    connect(&source, &Source::received, this, [&](const QByteArray& bytes) { data += bytes; });
    connect(&source, &Source::sent, this, [&](quint64 id) { sent.push_back(id); });
    source.open();
    QVERIFY(source.localPort() != 0);
    source.send(1, "nobody to send to yet");

    QUdpSocket device;
    QVERIFY(device.bind(QHostAddress::LocalHost));
    device.writeDatagram("one", QHostAddress::LocalHost, source.localPort());
    device.writeDatagram("two", QHostAddress::LocalHost, source.localPort());
    QTRY_COMPARE(data, QByteArray("onetwo"));
    QVERIFY(sent.empty());
    source.send(2, "answer");
    QTRY_VERIFY(device.hasPendingDatagrams());
    QCOMPARE(device.receiveDatagram().data(), QByteArray("answer"));
    source.close();
    QCOMPARE(sent, std::vector<quint64>{2});
    QCOMPARE(notSent, std::vector<quint64>{1});
}

void TestLink::udpRejectsBadAddress() {
    Watched watched(sourceFactory(UdpSettings{0, QStringLiteral("no such address"), 1}, weather()),
                    kFast);
    watched.link.start();
    QCOMPARE(watched.states.back().detail, std::string("\"no such address\" is not an IP address"));
}

void TestLink::missingSerialPort() {
#ifdef DS_WITH_SERIAL
    SerialSettings settings;
    settings.port = QStringLiteral("COM250");
    Watched watched(sourceFactory(settings, weather()), kFast);
    watched.link.start();
    QCOMPARE(watched.state(), LinkState::Waiting);
    QVERIFY(!watched.states.back().detail.empty());
    QCOMPARE(watched.count(LinkState::Connected), 0);
#else
    QSKIP("Needs Qt Serial Port");
#endif
}

void TestLink::serialOverPseudoTerminal() {
#if defined(DS_WITH_SERIAL) && defined(Q_OS_LINUX)
    int device = -1;
    int terminal = -1;
    std::array<char, 256> name{};
    QCOMPARE(openpty(&device, &terminal, name.data(), nullptr, nullptr), 0);
    SerialSettings settings;
    settings.port = QString::fromLatin1(name.data());
    LinkPolicy policy = kFast;
    policy.silenceLimit = 0ms;
    Watched watched(sourceFactory(settings, weather()), policy);
    watched.link.start();
    QVERIFY2(watched.state() == LinkState::Connected, watched.states.back().detail.c_str());
    QCOMPARE(write(device, "\x00\x11hello", 7), 7);
    QTRY_COMPARE(watched.data, QByteArray("\x00\x11hello", 7));
    watched.link.send(1, "ping");
    QTRY_COMPARE(watched.sent, std::vector<quint64>{1});
    std::array<char, 16> buffer{};
    QCOMPARE(read(device, buffer.data(), buffer.size()), 4);

    // The device is pulled out.
    ::close(device);
    ::close(terminal);
    const bool noticed =
        QTest::qWaitFor([&] { return watched.count(LinkState::Waiting) >= 2; }, 3000);
    QStringList history;
    for (const State& state : watched.states) {
        history += QString::number(static_cast<int>(state.state)) + QLatin1Char(' ') +
                   QString::fromStdString(state.detail);
    }
    QVERIFY2(noticed, qPrintable(history.join(QStringLiteral("; "))));
    watched.link.stop();
    QCOMPARE(watched.state(), LinkState::Stopped);
#else
    QSKIP("Needs Qt Serial Port and a pseudo-terminal");
#endif
}

namespace {

/// A driver that hangs inside open(), like some Bluetooth ports do.
class StuckSource final : public Source {
public:
    explicit StuckSource(std::shared_ptr<std::binary_semaphore> release)
        : m_release(std::move(release)) {}
    void open() override {
        m_release->acquire();
        emit opened();
    }
    void close() override {}

private:
    bool writeBytes(const QByteArray& /*bytes*/) override { return true; }
    /// Shared: the thread of the driver may outlive the test function.
    std::shared_ptr<std::binary_semaphore> m_release;
};

} // namespace

void TestLink::stuckDriverDoesNotBlock() {
    const auto release = std::make_shared<std::binary_semaphore>(0);
    Engine engine;
    engine.start([release] { return std::make_unique<StuckSource>(release); }, weather(), kFast,
                 QStringLiteral("stuck"), 0);
    QTest::qWait(100);
    const auto stuckStore = engine.store();
    QCOMPARE(stuckStore->status().state, LinkState::Connecting);

    QElapsedTimer timer;
    timer.start();
    engine.stop();
    engine.start(SimulatorSettings{.device = {.packetsPerSecond = 100}}, weather(), kFast);
    QVERIFY(timer.elapsed() < 200);
    QTRY_VERIFY(engine.store()->status().counters.good > 10);

    // The driver wakes up at last. The stopped session must not come back to life.
    release->release();
    QTest::qWait(100);
    QCOMPARE(stuckStore->status().state, LinkState::Stopped);
    QCOMPARE(Engine::stuckThreads(), 0);
}

void TestLink::simulatorFaults_data() {
    QTest::addColumn<bool>("silent");
    QTest::newRow("the device disappears") << false;
    QTest::newRow("the device falls silent") << true;
}

void TestLink::simulatorFaults() {
    QFETCH(bool, silent);
    SimulatorSettings settings{.device = {.packetsPerSecond = 200}};
    (silent ? settings.silentAfter : settings.disconnectAfter) = 300ms;
    Engine engine;
    engine.start(settings, weather(), kFast);
    const auto store = engine.store();
    const auto connections = [&store] {
        const auto events = store->eventsAfter(0);
        return std::ranges::count_if(events, [](const NumberedEvent& item) {
            return item.event.message.english() == "Connected";
        });
    };
    QTRY_VERIFY_WITH_TIMEOUT(connections() >= 3, 5000);
    QVERIFY(store->status().counters.good > 60);
    QCOMPARE(store->status().counters.lost, 0U); // a new connection is not a loss
}

void TestLink::startAndStopManyTimes() {
    Engine engine;
    for (int i = 0; i < 60; ++i) {
        engine.start(SimulatorSettings{.device = {.packetsPerSecond = 5000}}, weather(), kFast);
        engine.send(Command{.line = "PING"});
        QTest::qWait(i % 7);
        if (i % 3 == 0) {
            engine.stop();
            QVERIFY(!engine.running());
        }
    }
    engine.start(SimulatorSettings{.device = {.packetsPerSecond = 5000}}, weather(), kFast);
    QTRY_VERIFY(engine.store()->status().counters.good > 100);
}

QTEST_GUILESS_MAIN(TestLink)
#include "tst_link.moc"
