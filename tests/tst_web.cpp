// The web view: who may connect, what they get, and viewers that behave badly.
#include "web/web_server.h"

#include <QNetworkInterface>
#include <QTcpServer>
#include <QTcpSocket>
#include <QtTest>

#include <httplib.h>
#include <nlohmann/json.hpp>

using namespace ds;
using namespace std::chrono_literals;
using Json = nlohmann::json;

namespace {

PacketFormat weather() {
    return std::get<PacketFormat>(
        loadPacketFormat(std::filesystem::path(DS_FORMATS_DIR) / "weather-station.json"));
}

std::shared_ptr<LiveStore> filledStore(PacketFormat format = weather()) {
    auto store = std::make_shared<LiveStore>(std::move(format), 0);
    Decoder decoder(store->format());
    DecodedBatch batch;
    for (int i = 0; i < 50; ++i) {
        const std::vector<double> values{
            static_cast<double>(i), i == 49 ? 45.0 : 20.0, 50, 1000, 3, 1};
        decoder.feed(100ms * i, encodePacket(store->format(), values), batch);
    }
    store->setRecordedTime(5s);
    store->apply(batch, decoder.counters());
    store->setState(LinkState::Connected);
    return store;
}

/// An address of this computer in the network, or nothing on a machine without one.
std::string networkAddress() {
    for (const QHostAddress& address : QNetworkInterface::allAddresses()) {
        if (address.protocol() == QAbstractSocket::IPv4Protocol && !address.isLoopback()) {
            return address.toString().toStdString();
        }
    }
    return {};
}

} // namespace

/// These tests open a port to the network. Windows may ask the user about it, so they run only
/// where nobody is disturbed.
bool networkTests() {
    return qEnvironmentVariableIsSet("DS_NETWORK_TESTS");
}

#define DS_NETWORK_TEST()                                                                          \
    if (!networkTests()) {                                                                         \
        QSKIP("Opens a port to the network; set DS_NETWORK_TESTS=1 to run");                       \
    }

class TestWeb : public QObject {
    Q_OBJECT

private slots:
    void init();
    void cleanup();

    void isOffUntilStarted();
    void givesThePage();
    void listensOnlyOnThisComputer();
    void knowsLocalAddresses();
    void networkNeedsTheCode();
    void wrongCodesAreLimited();
    void refusesShortCode();
    void refusesForeignNames_data();
    void refusesForeignNames();
    void hasNoWayToChangeAnything();
    void viewerGetsFreshValues();
    void viewerChoosesTheGraph();
    void foreignPageCannotOpenSocket();
    void viewersHaveALimit();
    void slowViewerDoesNotHoldOthers();
    void deadViewerDoesNotHoldTheExit();
    void portInUse();
    void stopsQuicklyWithViewers();
    void startsAgainAfterStop();
    void stateSurvivesStrangeData();
    void graphNeverDisappears_data();
    void graphNeverDisappears();
    void unknownLossIsNotZero();
    void scaledYesNoIsANumber();
    void codesAreRandom();

private:
    [[nodiscard]] httplib::Client client(const std::string& host = "127.0.0.1") const {
        httplib::Client result(host, m_server->port());
        result.set_connection_timeout(2s);
        result.set_read_timeout(3s);
        return result;
    }
    [[nodiscard]] std::string socketUrl() const {
        return "ws://127.0.0.1:" + std::to_string(m_server->port()) + "/ws";
    }

    std::shared_ptr<CurrentStore> m_current;
    std::shared_ptr<LiveStore> m_store;
    std::unique_ptr<WebServer> m_server;
};

void TestWeb::init() {
    m_store = filledStore();
    m_current = std::make_shared<CurrentStore>();
    m_current->set(m_store);
    m_server = std::make_unique<WebServer>(m_current);
}

void TestWeb::cleanup() {
    m_server.reset();
}

void TestWeb::isOffUntilStarted() {
    QVERIFY(!m_server->running());
    QCOMPARE(m_server->port(), 0);
    m_server->stop(); // harmless
}

void TestWeb::givesThePage() {
    QVERIFY(m_server->start({.port = 0}).empty());
    httplib::Client web = client();
    const auto page = web.Get("/");
    QVERIFY(page);
    QCOMPARE(page->status, 200);
    QVERIFY(page->body.find("<canvas") != std::string::npos);
    QVERIFY(page->get_header_value("Content-Security-Policy").starts_with("default-src 'none'"));
    QVERIFY(web.Get("/page.js")->body.find("WebSocket") != std::string::npos);
    QVERIFY(web.Get("/page.css")->body.find("prefers-color-scheme") != std::string::npos);
    QCOMPARE(web.Get("/session")->body, std::string("{\"allowed\":true,\"full\":false}"));
    QCOMPARE(web.Get("/other")->status, 404);
}

void TestWeb::listensOnlyOnThisComputer() {
    DS_NETWORK_TEST()
    const std::string address = networkAddress();
    if (address.empty()) {
        QSKIP("This machine has no network address");
    }
    QVERIFY(m_server->start({.port = 0}).empty());
    QVERIFY(client().Get("/"));
    QVERIFY(!client(address).Get("/")); // there is nobody at the network address

    // And with the explicit choice there is.
    QVERIFY(m_server->start({.port = 0, .localNetwork = true, .accessCode = "ABCD2345"}).empty());
    const auto page = client(address).Get("/");
    QVERIFY(page);
    QCOMPARE(page->status, 200);
}

void TestWeb::knowsLocalAddresses() {
    for (const char* const local : {"127.0.0.1", "10.0.0.7", "192.168.1.5", "172.16.0.1",
                                    "172.31.255.255", "169.254.10.20"}) {
        QVERIFY2(isLocalAddress(local), local);
    }
    for (const char* const foreign :
         {"8.8.8.8", "172.15.0.1", "172.32.0.1", "192.169.1.5", "100.64.0.1", "", "10.0.0",
          "10.0.0.1.2", "10.0.0.256", "10.0.0.1x", "::1"}) {
        QVERIFY2(!isLocalAddress(foreign), foreign);
    }
}

void TestWeb::networkNeedsTheCode() {
    DS_NETWORK_TEST()
    QVERIFY(m_server->start({.port = 0, .localNetwork = true, .accessCode = "ABCD2345"}).empty());
    httplib::Client web = client();
    QCOMPARE(web.Get("/session")->body, std::string("{\"allowed\":false,\"full\":false}"));
    httplib::ws::WebSocketClient stranger(socketUrl());
    const auto refused = stranger.connect();
    QVERIFY(!refused);
    QCOMPARE(refused.status(), 401);
    httplib::ws::WebSocketClient guesser(socketUrl(), {{"Cookie", "devicescope=0123456789abcdef"}});
    QCOMPARE(guesser.connect().status(), 401);

    QCOMPARE(web.Post("/login", "WRONG234", "text/plain")->status, 403);
    const auto entered = web.Post("/login", "ABCD2345", "text/plain");
    QCOMPARE(entered->status, 204);
    const std::string cookie = entered->get_header_value("Set-Cookie");
    QVERIFY(cookie.find("HttpOnly") != std::string::npos);
    QVERIFY(cookie.find("SameSite=Strict") != std::string::npos);
    QVERIFY(cookie.find("ABCD2345") == std::string::npos); // the code itself does not travel again
    const std::string pair = cookie.substr(0, cookie.find(';'));
    httplib::ws::WebSocketClient viewer(socketUrl(), {{"Cookie", "theme=dark; " + pair}});
    QVERIFY(viewer.connect());
    std::string message;
    QVERIFY(viewer.read(message) == httplib::ws::Text);
    QCOMPARE(Json::parse(message)["device"]["en"], "Weather station");
}

void TestWeb::wrongCodesAreLimited() {
    DS_NETWORK_TEST()
    QVERIFY(m_server->start({.port = 0, .localNetwork = true, .accessCode = "ABCD2345"}).empty());
    httplib::Client web = client();
    for (int i = 0; i < WebServer::kWrongCodes; ++i) {
        QCOMPARE(web.Post("/login", "WRONG234", "text/plain")->status, 403);
    }
    QCOMPARE(web.Post("/login", "WRONG234", "text/plain")->status, 429);
    QCOMPARE(web.Post("/login", "ABCD2345", "text/plain")->status, 429); // even the right one
}

void TestWeb::refusesShortCode() {
    QVERIFY(!m_server->start({.port = 0, .localNetwork = true, .accessCode = "1234"}).empty());
    QVERIFY(!m_server->start({.port = 0, .localNetwork = true, .accessCode = ""}).empty());
    QVERIFY(!m_server->running());
}

void TestWeb::refusesForeignNames_data() {
    QTest::addColumn<QByteArray>("host");
    QTest::addColumn<bool>("network");
    QTest::addColumn<int>("status");
    QTest::newRow("a site that points to us") << QByteArray("evil.example") << false << 421;
    QTest::newRow("the same in the network") << QByteArray("evil.example") << true << 421;
    QTest::newRow("other port") << QByteArray("localhost:1") << false << 421;
    QTest::newRow("network address, local mode") << QByteArray("192.168.1.5") << false << 421;
    QTest::newRow("network address, network mode") << QByteArray("192.168.1.5") << true << 200;
}

void TestWeb::refusesForeignNames() {
    QFETCH(QByteArray, host);
    QFETCH(bool, network);
    QFETCH(int, status);
    if (network) {
        DS_NETWORK_TEST()
    }
    QVERIFY(
        m_server->start({.port = 0, .localNetwork = network, .accessCode = "ABCD2345"}).empty());
    std::string name = host.toStdString();
    if (!host.contains(':')) {
        name += ":" + std::to_string(m_server->port());
    }
    const auto answer = client().Get("/session", httplib::Headers{{"Host", name}});
    QVERIFY(answer);
    QCOMPARE(answer->status, status);
}

void TestWeb::hasNoWayToChangeAnything() {
    QVERIFY(m_server->start({.port = 0}).empty());
    httplib::Client web = client();
    for (const char* const path : {"/", "/ws", "/session", "/send", "/state"}) {
        QVERIFY(web.Post(path, "x", "text/plain")->status >= 400);
        QVERIFY(web.Put(path, "x", "text/plain")->status >= 400);
        QVERIFY(web.Delete(path)->status >= 400);
    }
    QCOMPARE(web.Post("/login", "x", "text/plain")->status, 403); // no code, nothing to enter
    QCOMPARE(web.Post("/login", std::string(100'000, 'x'), "text/plain")->status, 413);
}

void TestWeb::viewerGetsFreshValues() {
    QVERIFY(m_server->start({.port = 0}).empty());
    httplib::ws::WebSocketClient viewer(socketUrl());
    QVERIFY(viewer.connect());
    std::string message;
    QVERIFY(viewer.read(message) == httplib::ws::Text);
    const Json state = Json::parse(message);
    QCOMPARE(state["state"], "connected");
    QCOMPARE(state["good"], 50);
    QCOMPARE(state["fields"].size(), 6U);
    QCOMPARE(state["fields"][1]["value"], 45.0);
    QCOMPARE(state["fields"][1]["uk"], "Температура");
    QCOMPARE(state["fields"][1]["limit"], 1); // above 40
    QCOMPARE(state["graph"]["field"], 1);
    QCOMPARE(state["graph"]["points"].size(), 50U);
    QCOMPARE(m_server->viewers(), 1);

    // A new session on the screen is a new session on the phone.
    m_current->set(nullptr);
    QVERIFY(viewer.read(message) == httplib::ws::Text);
    QCOMPARE(Json::parse(message)["state"], "stopped");
    viewer.close();
    QTRY_COMPARE(m_server->viewers(), 0);
}

void TestWeb::viewerChoosesTheGraph() {
    QVERIFY(m_server->start({.port = 0}).empty());
    httplib::ws::WebSocketClient viewer(socketUrl());
    QVERIFY(viewer.connect());
    for (const char* const text : {"graph 2", "graph 99999", "graph x", "", "stop", "graph 3"}) {
        QVERIFY(viewer.send(std::string(text)));
    }
    std::string message;
    const auto choosen = [&] {
        for (int i = 0; i < 4; ++i) {
            if (viewer.read(message) != httplib::ws::Text) {
                return false;
            }
            if (Json::parse(message)["graph"]["field"] == 3) {
                return true;
            }
        }
        return false;
    };
    QVERIFY(choosen());
    // A viewer that says too much is dropped; the others stay.
    QVERIFY(viewer.send(std::string(10'000, 'x')));
    while (viewer.read(message) == httplib::ws::Text) {
    }
    httplib::ws::WebSocketClient other(socketUrl());
    QVERIFY(other.connect());
}

void TestWeb::foreignPageCannotOpenSocket() {
    QVERIFY(m_server->start({.port = 0}).empty());
    httplib::ws::WebSocketClient evil(socketUrl(), {{"Origin", "http://evil.example"}});
    QCOMPARE(evil.connect().status(), 403);
    httplib::ws::WebSocketClient own(
        socketUrl(), {{"Origin", "http://127.0.0.1:" + std::to_string(m_server->port())}});
    QVERIFY(own.connect());
}

void TestWeb::viewersHaveALimit() {
    QVERIFY(m_server->start({.port = 0}).empty());
    std::vector<std::unique_ptr<httplib::ws::WebSocketClient>> viewers;
    for (int i = 0; i < WebServer::kMostViewers; ++i) {
        viewers.push_back(std::make_unique<httplib::ws::WebSocketClient>(socketUrl()));
        QVERIFY(viewers.back()->connect());
    }
    QTRY_COMPARE(m_server->viewers(), WebServer::kMostViewers);
    httplib::ws::WebSocketClient extra(socketUrl());
    QCOMPARE(extra.connect().status(), 503);
    QCOMPARE(client().Get("/")->status, 200); // the page itself still opens and knows why
    QCOMPARE(client().Get("/session")->body, std::string("{\"allowed\":true,\"full\":true}"));
    viewers.pop_back();
    QTRY_VERIFY(m_server->viewers() < WebServer::kMostViewers);
    httplib::ws::WebSocketClient next(socketUrl());
    QVERIFY(next.connect());
}

namespace {

/// Opens the socket like a browser and then does nothing: does not read, does not answer.
bool openDeadViewer(QTcpSocket& socket, int port) {
    socket.setReadBufferSize(1);
    socket.connectToHost(QHostAddress::LocalHost, static_cast<quint16>(port));
    if (!socket.waitForConnected()) {
        return false;
    }
    socket.write("GET /ws HTTP/1.1\r\nHost: 127.0.0.1:" + QByteArray::number(port) +
                 "\r\nUpgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Version: 13\r\n"
                 "Sec-WebSocket-Key: dGhlIHNhbXBsZSBub25jZQ==\r\n\r\n");
    return socket.waitForBytesWritten();
}

} // namespace

void TestWeb::slowViewerDoesNotHoldOthers() {
    // Long names make every message large, so the buffers of a viewer that does not read fill up.
    PacketFormat format = weather();
    for (Field& field : format.fields) {
        field.label = std::string(150'000, 'x');
    }
    m_current->set(filledStore(format));
    QVERIFY(m_server->start({.port = 0}).empty());
    QTcpSocket slow;
    QVERIFY(openDeadViewer(slow, m_server->port()));
    QTRY_COMPARE(m_server->viewers(), 1);

    httplib::ws::WebSocketClient good(socketUrl());
    QVERIFY(good.connect());
    QTRY_COMPARE(m_server->viewers(), 2);
    // The good one reads all the time and never waits long; meanwhile the slow one is dropped.
    QElapsedTimer all;
    all.start();
    qint64 longest = 0;
    std::string message;
    while (m_server->viewers() == 2 && all.elapsed() < 30'000) {
        QElapsedTimer one;
        one.start();
        QVERIFY(good.read(message) == httplib::ws::Text);
        longest = std::max(longest, one.elapsed());
    }
    QCOMPARE(m_server->viewers(), 1);
    QVERIFY2(longest < 2000, qPrintable(QString::number(longest)));
    for (int i = 0; i < 3; ++i) { // and it is the good one that has stayed
        QVERIFY(good.read(message) == httplib::ws::Text);
    }
    QVERIFY(good.is_open());
}

void TestWeb::deadViewerDoesNotHoldTheExit() {
    QVERIFY(m_server->start({.port = 0}).empty());
    QTcpSocket asleep; // a phone in a pocket: the connection is there, but nobody answers
    QVERIFY(openDeadViewer(asleep, m_server->port()));
    QTRY_COMPARE(m_server->viewers(), 1);
    QElapsedTimer timer;
    timer.start();
    m_server.reset();
    QVERIFY2(timer.elapsed() < 3500, qPrintable(QString::number(timer.elapsed())));
}

void TestWeb::portInUse() {
    QTcpServer other;
    QVERIFY(other.listen(QHostAddress::LocalHost));
    const Message error = m_server->start({.port = other.serverPort()});
    QCOMPARE(error.english(),
             "Port " + std::to_string(other.serverPort()) + " is taken by another program");
    QVERIFY(!m_server->running());
    WebServer second(m_current);
    QVERIFY(m_server->start({.port = 0}).empty());
    QVERIFY(!second.start({.port = m_server->port()}).empty()); // also when the other one is ours
}

void TestWeb::stopsQuicklyWithViewers() {
    QVERIFY(m_server->start({.port = 0}).empty());
    httplib::ws::WebSocketClient viewer(socketUrl());
    QVERIFY(viewer.connect());
    std::string message;
    QVERIFY(viewer.read(message) == httplib::ws::Text);
    QElapsedTimer timer;
    timer.start();
    m_server->stop();
    QVERIFY(timer.elapsed() < 100); // the window does not wait
    QVERIFY(!m_server->running());
    while (viewer.read(message) == httplib::ws::Text) {
    }
    QVERIFY(!viewer.is_open());
    m_server.reset();
    QVERIFY2(timer.elapsed() < 3000, qPrintable(QString::number(timer.elapsed())));
}

void TestWeb::startsAgainAfterStop() {
    QVERIFY(m_server->start({.port = 0}).empty());
    const int port = m_server->port();
    for (int i = 0; i < 5; ++i) {
        m_server->stop();
        QVERIFY(m_server->start({.port = port}).empty());
        QCOMPARE(client().Get("/")->status, 200);
    }
}

void TestWeb::stateSurvivesStrangeData() {
    PacketFormat format = weather();
    format.name = "\xFF\xFE broken utf-8";
    LiveStore store(format, 0);
    DecodedBatch batch;
    batch.times = {1s};
    batch.values = {std::nan(""), std::numeric_limits<double>::infinity(), 1e308, 0, 0, 0};
    store.apply(batch, {});
    const Json state = Json::parse(stateJson(&store, 1));
    QVERIFY(state["fields"][0]["value"].is_null());
    QVERIFY(state["fields"][1]["value"].is_null());
    QCOMPARE(state["fields"][2]["value"], 1e308);
    QVERIFY(Json::parse(stateJson(&store, 1000)).contains("fields")); // no such field
    QCOMPARE(Json::parse(stateJson(nullptr, 0))["state"], "stopped");
}

/// The viewer chose field 5, and then a device with fewer fields was connected.
void TestWeb::graphNeverDisappears_data() {
    QTest::addColumn<QByteArray>("fields");
    QTest::addColumn<int>("shown");
    QTest::newRow("number first") << QByteArray(R"({ "name": "n", "type": "u8",
                                                     "role": "sequence" },
                                                   { "name": "a", "type": "u8" })")
                                  << 1;
    QTest::newRow("one field") << QByteArray(R"({ "name": "a", "type": "u8" })") << 0;
    QTest::newRow("only a number") << QByteArray(R"({ "name": "n", "type": "u8",
                                                      "role": "sequence" })")
                                   << 0;
}

void TestWeb::graphNeverDisappears() {
    QFETCH(QByteArray, fields);
    QFETCH(int, shown);
    const FormatResult format =
        parsePacketFormat(R"({ "name": "Few", "byteOrder": "big", "start": "01", "fields": [ )" +
                          fields.toStdString() + " ] }");
    QVERIFY(std::holds_alternative<PacketFormat>(format));
    const LiveStore store(std::get<PacketFormat>(format), 0);
    const Json state = Json::parse(stateJson(&store, 5));
    QVERIFY(state.contains("graph"));
    QCOMPARE(state["graph"]["field"].get<int>(), shown);
}

void TestWeb::unknownLossIsNotZero() {
    const auto numbered = filledStore();
    QVERIFY(Json::parse(stateJson(numbered.get(), 1))["lost"].is_number());
    PacketFormat format = weather();
    format.fields[0].role = FieldRole::Value;
    const LiveStore store(format, 0);
    QVERIFY(Json::parse(stateJson(&store, 1))["lost"].is_null());
}

/// The states 1 and 2 of a valve: the window shows a number, and the page must do the same.
void TestWeb::scaledYesNoIsANumber() {
    PacketFormat format = weather();
    const LiveStore plain(format, 0);
    QVERIFY(Json::parse(stateJson(&plain, 1))["fields"][5].contains("bool"));
    format.fields[5].offset = 1;
    const LiveStore scaled(format, 0);
    QVERIFY(!Json::parse(stateJson(&scaled, 1))["fields"][5].contains("bool"));
}

void TestWeb::codesAreRandom() {
    std::set<std::string> codes;
    for (int i = 0; i < 200; ++i) {
        const std::string code = WebServer::makeAccessCode();
        QCOMPARE(code.size(), 8U);
        codes.insert(code);
    }
    QCOMPARE(codes.size(), 200U);
}

QTEST_GUILESS_MAIN(TestWeb)
#include "tst_web.moc"
