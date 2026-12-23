// Decoder, history, live store, port search and pauses: everything of the core that is not parsing.
#include "core/backoff.h"
#include "core/decoder.h"
#include "core/live_store.h"
#include "core/port_match.h"

#include <QtTest>

#include <cmath>
#include <ctime>
#include <limits>
#include <thread>

using namespace ds;
using namespace std::chrono_literals;

namespace {

PacketFormat testFormat() {
    return std::get<PacketFormat>(parsePacketFormat(R"({
      "name": "t", "byteOrder": "little", "start": "AA 55",
      "length": { "type": "u8", "max": 60 },
      "fields": [ { "name": "n", "type": "u8", "role": "sequence" },
                  { "name": "v", "type": "i16", "min": 0, "max": 100 } ],
      "checksum": { "type": "crc16-modbus" }
    })"));
}

Bytes packet(double number, double value) {
    static const PacketFormat format = testFormat();
    return encodePacket(format, std::vector<double>{number, value});
}

} // namespace

class TestLive : public QObject {
    Q_OBJECT

private slots:
    void decodesValuesAndCounts();
    void quietLineEndsUnfinishedPacket();
    void liveAndReplayGiveTheSame();
    void restartIsNotALoss();
    void restartAfterSilenceKeepsTheTimes();
    void limitEventsDoNotRepeat();
    void limitOfZeroDoesNotRepeatEvents_data();
    void limitOfZeroDoesNotRepeatEvents();
    void valueOnItsLimitIsNormalAfterAWhile();
    void longEntriesAreCut();

    void historyKeepsMemoryLimit();
    void historyKeepsShortSpikes();
    void historyJoinsPointsToColumns();
    void historySkipsNotANumber();

    void infiniteValueDoesNotSpoilItsNeighbours();

    void sleepOfTheComputerIsCounted();
    void stoppedSessionStandsStill();
    void storeNumbersLogEntries();
    void storeKeepsMemoryLimit();
    void storeMeasuresRate();
    void storeIsSafeBetweenThreads();

    void findsSamePort_data();
    void findsSamePort();
    void pausesGrow();
};

void TestLive::decodesValuesAndCounts() {
    const PacketFormat format = testFormat();
    Decoder decoder(format);
    DecodedBatch batch;
    Bytes broken = packet(2, 6);
    broken[4] ^= 0xFFU;
    decoder.feed(1s, packet(1, 5), batch);
    decoder.feed(2s, broken, batch);
    decoder.feed(3s, packet(3, 7), batch);
    decoder.feed(4s, Bytes{1, 2, 3}, batch);
    decoder.sent(5s, Bytes{9}, batch);
    QCOMPARE(batch.times, (std::vector<Micros>{1s, 3s}));
    QCOMPARE(batch.values, (std::vector<double>{1, 5, 3, 7}));
    QCOMPARE(batch.log.size(), 5U);
    QVERIFY(batch.log[1].kind == LogKind::Broken);
    QVERIFY(batch.log[3].kind == LogKind::Loose);
    QVERIFY(batch.log[4].kind == LogKind::Sent);
    const Counters& counters = decoder.counters();
    QCOMPARE(counters.good, 2U);
    QCOMPARE(counters.broken, 1U);
    QCOMPARE(counters.lost, 1U);
    QCOMPARE(counters.looseBytes, 3U);
    QCOMPARE(counters.bytesIn, 3 * packet(1, 1).size() + 3);
    QCOMPARE(counters.bytesOut, 1U);
}

void TestLive::quietLineEndsUnfinishedPacket() {
    Decoder decoder(testFormat());
    DecodedBatch batch;
    // A false start that asks for 60 bytes, then a good packet, then nothing.
    decoder.feed(1s, Bytes{0xAA, 0x55, 60}, batch);
    decoder.feed(1s + 10ms, packet(1, 5), batch);
    decoder.idle(1s + 100ms, batch);
    QCOMPARE(batch.times.size(), 0U);
    decoder.idle(1s + 10ms + Decoder::kQuiet, batch);
    QCOMPARE(batch.times.size(), 1U);
    QCOMPARE(decoder.counters().broken, 1U);
}

void TestLive::liveAndReplayGiveTheSame() {
    // The live session has a timer that calls idle(); the replay only sees the same data with the
    // same times. The results must be equal, down to the times.
    std::vector<std::pair<Micros, Bytes>> records;
    Micros at{0};
    for (int i = 0; i < 300; ++i) {
        Bytes bytes = packet(i % 256, i % 100);
        if (i % 7 == 0) {
            bytes.resize(4);
        }
        if (i % 11 == 0) {
            bytes.insert(bytes.begin(), {0xAA, 0x55, 60});
        }
        at += std::chrono::milliseconds(i % 13 == 0 ? 400 : 17 * (i % 5));
        records.emplace_back(at, bytes);
    }
    const PacketFormat format = testFormat();
    Decoder live(format);
    Decoder replay(format);
    DecodedBatch liveBatch;
    DecodedBatch replayBatch;
    Micros clock{0};
    for (const auto& [time, bytes] : records) {
        for (; clock < time; clock += 50ms) {
            live.idle(clock, liveBatch);
        }
        live.feed(time, bytes, liveBatch);
        replay.feed(time, bytes, replayBatch);
    }
    QVERIFY(liveBatch.times.size() > 200);
    QVERIFY(liveBatch.times == replayBatch.times);
    QVERIFY(liveBatch.values == replayBatch.values);
    QCOMPARE(live.counters().broken, replay.counters().broken);
    QCOMPARE(live.counters().looseBytes, replay.counters().looseBytes);
}

void TestLive::restartIsNotALoss() {
    Decoder decoder(testFormat());
    DecodedBatch batch;
    decoder.feed(1s, packet(1, 5), batch);
    decoder.feed(1s, Bytes{0xAA, 0x55, 3}, batch); // cut by the end of the connection
    decoder.restart(2s, batch);
    decoder.feed(3s, packet(90, 5), batch);
    QCOMPARE(batch.times.size(), 2U);
    QCOMPARE(decoder.counters().lost, 0U);
    QCOMPARE(decoder.counters().broken, 1U);
}

/// Export and replay have no timer that calls idle(). A packet that was held back before a long
/// silence must still get the time that the live view gave it.
void TestLive::restartAfterSilenceKeepsTheTimes() {
    Decoder decoder(testFormat());
    DecodedBatch batch;
    Bytes held{0xAA, 0x55, 60}; // a false start that asks for more than ever comes
    const Bytes good = packet(1, 5);
    held.insert(held.end(), good.begin(), good.end());
    decoder.feed(1s, held, batch);
    QCOMPARE(batch.times.size(), 0U);
    decoder.restart(2h, batch);
    QCOMPARE(batch.times, (std::vector<Micros>{1s + Decoder::kQuiet}));
}

/// Two percent of a limit of zero is nothing, so the value needs another margin.
void TestLive::limitOfZeroDoesNotRepeatEvents_data() {
    QTest::addColumn<QByteArray>("limit");
    QTest::newRow("min") << QByteArray("\"min\": 0");
    QTest::newRow("max") << QByteArray("\"max\": 0");
}

void TestLive::limitOfZeroDoesNotRepeatEvents() {
    QFETCH(QByteArray, limit);
    const auto format = std::get<PacketFormat>(parsePacketFormat(
        R"({ "name": "z", "byteOrder": "big", "start": "01",
             "fields": [ { "name": "v", "type": "i16", "scale": 0.01, )" +
        limit.toStdString() + " } ] }"));
    Decoder decoder(format);
    DecodedBatch batch;
    for (int i = 0; i < 200; ++i) {
        const double value = i % 2 == 0 ? -0.01 : 0.01; // trembles by the last digit
        decoder.feed(Micros(i), encodePacket(format, std::vector<double>{value}), batch);
    }
    QCOMPARE(batch.limits.size(), 1U);
    // A real change of the value still ends the alarm.
    const double normal = limit.contains("min") ? 5 : -5;
    decoder.feed(1s, encodePacket(format, std::vector<double>{normal}), batch);
    QCOMPARE(batch.limits.size(), 2U);
    QVERIFY(batch.limits[1].state == LimitState::Normal);
}

/// An error code: zero is good, and it never goes below zero.
void TestLive::valueOnItsLimitIsNormalAfterAWhile() {
    const auto format = std::get<PacketFormat>(parsePacketFormat(
        R"({ "name": "z", "byteOrder": "big", "start": "01",
             "fields": [ { "name": "error", "type": "i16", "max": 0 } ] })"));
    Decoder decoder(format);
    DecodedBatch batch;
    const auto feed = [&](Micros at, double value) {
        decoder.feed(at, encodePacket(format, std::vector<double>{value}), batch);
    };
    feed(1s, 0);
    feed(2s, 7);
    feed(3s, 0);
    feed(5s, 0);
    QCOMPARE(batch.limits.size(), 1U);
    feed(6s, 7); // it was too early to call it normal
    feed(7s, 0);
    feed(11s, 0);
    QCOMPARE(batch.limits.size(), 1U);
    feed(12s, 0);
    QCOMPARE(batch.limits.size(), 2U);
    QVERIFY(batch.limits[1].state == LimitState::Normal);
    QVERIFY(batch.limits[1].at == 12s);
}

void TestLive::limitEventsDoNotRepeat() {
    Decoder decoder(testFormat());
    DecodedBatch batch;
    int number = 0;
    // The range is 0..100, so a value has to come back to 98 to be normal again.
    for (const double value : {50, 101, 100, 99, 101, 98, 101, 50, -1, 1, 2}) {
        decoder.feed(Micros(number), packet(number, value), batch);
        ++number;
    }
    std::vector<LimitState> states;
    for (const LimitChange& change : batch.limits) {
        QCOMPARE(change.field, 1U);
        states.push_back(change.state);
    }
    QVERIFY(states == (std::vector{LimitState::Above, LimitState::Normal, LimitState::Above,
                                   LimitState::Normal, LimitState::Below, LimitState::Normal}));
    QCOMPARE(batch.limits[0].value, 101.0);
}

void TestLive::longEntriesAreCut() {
    Decoder decoder(testFormat());
    DecodedBatch batch;
    decoder.feed(1s, Bytes(10'000, 0x11), batch);
    QCOMPARE(batch.log.size(), 1U);
    QCOMPARE(batch.log[0].bytes.size(), 10'000U); // whoever looks for an answer needs all of it
    LiveStore store(testFormat(), 0);
    store.apply(batch, decoder.counters());
    const auto shown = store.logAfter(0, 10);
    QCOMPARE(shown[0].entry.bytes.size(), LiveStore::kLogBytes);
    QCOMPARE(shown[0].entry.fullSize, 10'000U);
}

void TestLive::historyKeepsMemoryLimit() {
    History history(1, 1000, 50);
    for (int i = 0; i < 100'000; ++i) {
        const double value = i;
        history.add(std::chrono::milliseconds(i), std::span(&value, 1));
    }
    QCOMPARE(history.sampleCount(), 1000U);
    QCOMPARE(history.slotCount(), 50U);
    // The last second comes from single packets, a longer time from the slots.
    const auto exact = history.read(0, 99'500ms, 99'999ms, 10'000);
    QCOMPARE(exact.size(), 501U); // and one point before the left edge
    QCOMPARE(exact.back().high, 99'999.0);
    const auto rough = history.read(0, 95'000ms, 99'999ms, 10'000);
    QCOMPARE(rough.front().low, 95'000.0);
    QCOMPARE(rough.front().high, 95'099.0);
    QCOMPARE(rough.size(), 50U);
}

void TestLive::historyKeepsShortSpikes() {
    History history(1, 500, 10'000);
    for (int i = 0; i < 60'000; ++i) {
        const double value = i == 1234 ? 1000 : 1;
        history.add(std::chrono::milliseconds(i), std::span(&value, 1));
    }
    const auto points = history.read(0, 0ms, 60s, 100); // a minute in 100 columns
    QVERIFY(points.size() <= 102);
    const auto highest = std::ranges::max_element(points, {}, &HistoryPoint::high);
    QCOMPARE(highest->high, 1000.0);
    QVERIFY(highest->at <= 1234ms);
}

void TestLive::historyJoinsPointsToColumns() {
    History history(2);
    for (int i = 0; i < 1000; ++i) {
        const std::array<double, 2> values{static_cast<double>(i), static_cast<double>(-i)};
        history.add(std::chrono::milliseconds(i), values);
    }
    const auto points = history.read(1, 0ms, 999ms, 100);
    QVERIFY(points.size() >= 100 && points.size() <= 113);
    QCOMPARE(points.back().low, -999.0);
    QCOMPARE(points.front().high, 0.0);
    QVERIFY(history.read(0, 5s, 6s, 100).size() == 1); // only the neighbour on the left
    QVERIFY(History(1).read(0, 0s, 1s, 100).empty());
}

void TestLive::historySkipsNotANumber() {
    History history(1, 10, 10);
    for (const double value : {1.0, std::nan(""), 3.0}) {
        history.add(1ms, std::span(&value, 1));
    }
    const auto points = history.read(0, 0ms, 10ms, 100);
    QCOMPARE(points.size(), 2U);
}

void TestLive::infiniteValueDoesNotSpoilItsNeighbours() {
    History history(1, 5, 100);
    const double infinity = std::numeric_limits<double>::infinity();
    for (int i = 0; i < 10;
         ++i) { // the samples of the first ones are gone, only their slot is left
        const double value = i == 3 ? infinity : i == 4 ? -infinity : 20.0 + i;
        history.add(std::chrono::milliseconds(i), std::span(&value, 1));
    }
    const auto points = history.read(0, 0ms, 1s, 100);
    QVERIFY(!points.empty());
    QCOMPARE(points.front().low, 20.0);
    QCOMPARE(points.front().high, 29.0);

    LiveStore store(testFormat(), 0);
    DecodedBatch batch;
    batch.times = {1s, 2s, 3s};
    batch.values = {1, 5, 2, infinity, 3, 7};
    store.apply(batch, {});
    const FieldState field = store.status().fields[1];
    QCOMPARE(field.lowest, 5.0);
    QCOMPARE(field.highest, 7.0);
}

namespace {

std::chrono::nanoseconds fakeTime{0};
std::chrono::nanoseconds fakeClock() {
    return fakeTime;
}

} // namespace

/// A clock that counts the sleep of the computer, unlike std::chrono::steady_clock on Linux.
void TestLive::sleepOfTheComputerIsCounted() {
    fakeTime = 5s;
    LiveStore store(testFormat(), 1'000'000, &fakeClock);
    fakeTime += 1h;
    QVERIFY(store.now() == 1h);
    fakeTime += 2h; // the lid is closed; a steady clock would stand still here
    QCOMPARE(store.wallMsAt(store.now()), 1'000'000 + 3 * 3'600'000);
#ifdef Q_OS_LINUX
    timespec expected{};
    QCOMPARE(clock_gettime(CLOCK_BOOTTIME, &expected), 0);
    const auto difference = sessionClock() - std::chrono::seconds(expected.tv_sec) -
                            std::chrono::nanoseconds(expected.tv_nsec);
    QVERIFY(difference >= 0ns && difference < 1s);
#endif
}

void TestLive::stoppedSessionStandsStill() {
    fakeTime = 0s;
    LiveStore store(testFormat(), 0, &fakeClock);
    store.setState(LinkState::Connected);
    Counters counters;
    for (int i = 0; i < 20; ++i) {
        fakeTime += 100ms;
        counters.good += 10;
        store.apply({}, counters);
    }
    QVERIFY(store.status().packetsPerSecond > 50);
    store.setState(LinkState::Stopped);
    fakeTime += 40s;
    QVERIFY(store.now() == 2s);
    QCOMPARE(store.status().packetsPerSecond, 0.0); // and not the last rate for ever
    store.setState(LinkState::Stopped);             // the worker says it once more
    QVERIFY(store.now() == 2s);
}

void TestLive::storeNumbersLogEntries() {
    LiveStore store(testFormat(), 0);
    DecodedBatch batch;
    for (int i = 0; i < 5; ++i) {
        batch.log.push_back({Micros(i), LogKind::Loose, BrokenReason::Checksum, Bytes{1}, 1});
    }
    store.apply(batch, {});
    store.apply(batch, {});
    const auto all = store.logAfter(0, 100);
    QCOMPARE(all.size(), 10U);
    QCOMPARE(all.front().number, 1U);
    QCOMPARE(all.back().number, 10U);
    QCOMPARE(store.logAfter(7, 100).front().number, 8U);
    QCOMPARE(store.logAfter(0, 3).front().number, 8U); // the latest three
    QVERIFY(store.logAfter(10, 100).empty());
}

void TestLive::storeKeepsMemoryLimit() {
    LiveStore store(testFormat(), 0);
    DecodedBatch batch;
    batch.log.resize(3 * LiveStore::kLogEntries);
    store.apply(batch, {});
    store.apply(batch, {});
    const auto all = store.logAfter(0, SIZE_MAX);
    QCOMPARE(all.size(), LiveStore::kLogEntries);
    QCOMPARE(all.back().number, 6 * LiveStore::kLogEntries);
    for (std::size_t i = 0; i < LiveStore::kEvents + 10; ++i) {
        store.addEvent({});
    }
    QCOMPARE(store.eventsAfter(0).size(), LiveStore::kEvents);
    QCOMPARE(store.eventsAfter(LiveStore::kEvents + 9).size(), 1U);
}

void TestLive::storeMeasuresRate() {
    LiveStore store(testFormat(), 0);
    Counters counters;
    for (int i = 0; i <= 50; ++i) { // five seconds, ten packets every 100 ms
        store.setRecordedTime(std::chrono::milliseconds(100 * i));
        counters.good += 10;
        counters.bytesIn += 200;
        store.apply({}, counters);
    }
    const LiveStatus status = store.status();
    QCOMPARE(status.packetsPerSecond, 100.0);
    QCOMPARE(status.bytesPerSecond, 2000.0);
    store.setRecordedTime(1min);
    QCOMPARE(store.status().packetsPerSecond, 0.0);
}

void TestLive::storeIsSafeBetweenThreads() {
    LiveStore store(testFormat(), 0);
    std::thread writer([&store] {
        Decoder decoder(testFormat());
        DecodedBatch batch;
        for (int i = 0; i < 20'000; ++i) {
            decoder.feed(store.now(), packet(i % 256, i % 120), batch);
            store.apply(batch, decoder.counters());
            batch.clear();
        }
        store.setState(LinkState::Ended);
    });
    std::uint64_t last = 0;
    bool ordered = true;
    while (store.status().state != LinkState::Ended) {
        for (const NumberedLogEntry& item : store.logAfter(last, 1000)) {
            ordered = ordered && item.number > last;
            last = item.number;
        }
        [[maybe_unused]] const auto points = store.history(1, 0s, store.now(), 200);
        std::this_thread::sleep_for(2ms); // a window reads much less often than this
    }
    writer.join();
    QVERIFY(ordered);
    QCOMPARE(store.status().counters.good, 20'000U);
    QCOMPARE(store.logAfter(0, 1).front().number, 20'000U);
}

void TestLive::findsSamePort_data() {
    QTest::addColumn<QString>("wanted");
    QTest::addColumn<QStringList>("available");
    QTest::addColumn<QString>("found");
    // name:vendor:product:serial number
    const QString usb = QStringLiteral("COM3:1a86:7523:A1");
    QTest::newRow("same place") << usb << QStringList{"COM1:0:0:", usb} << "COM3";
    QTest::newRow("other name") << usb << QStringList{"COM1:0:0:", "COM7:1a86:7523:A1"} << "COM7";
    QTest::newRow("name taken by another")
        << usb << QStringList{"COM3:1a86:7523:B2", "COM8:1a86:7523:A1"} << "COM8";
    QTest::newRow("only a stranger") << usb << QStringList{"COM3:1a86:7523:B2"} << "";
    QTest::newRow("unplugged") << usb << QStringList{"COM1:0:0:"} << "";
    const QString plain = QStringLiteral("COM3:1a86:7523:");
    QTest::newRow("no serial number, one") << plain << QStringList{"COM5:1a86:7523:"} << "COM5";
    QTest::newRow("no serial number, two equal")
        << plain << QStringList{"COM5:1a86:7523:", "COM6:1a86:7523:"} << "";
    QTest::newRow("no serial number, old name among two")
        << plain << QStringList{"COM5:1a86:7523:", "COM3:1a86:7523:"} << "COM3";
    QTest::newRow("built-in port")
        << "COM1:0:0:" << QStringList{"COM2:0:0:", "COM1:0:0:"} << "COM1";
    QTest::newRow("built-in port gone") << "COM1:0:0:" << QStringList{"COM2:0:0:"} << "";
}

void TestLive::findsSamePort() {
    QFETCH(QString, wanted);
    QFETCH(QStringList, available);
    QFETCH(QString, found);
    const auto port = [](const QString& text) {
        const QStringList parts = text.split(':');
        return PortIdentity{parts[0].toStdString(), parts[1].toUShort(nullptr, 16),
                            parts[2].toUShort(nullptr, 16), parts[3].toStdString()};
    };
    std::vector<PortIdentity> ports;
    for (const QString& item : available) {
        ports.push_back(port(item));
    }
    QCOMPARE(QString::fromStdString(findSamePort(port(wanted), ports).value_or("")), found);
}

void TestLive::pausesGrow() {
    Backoff backoff(500ms, 3s);
    std::vector<Backoff::Millis> pauses;
    for (int i = 0; i < 5; ++i) {
        pauses.push_back(backoff.next());
    }
    QVERIFY(pauses == (std::vector<Backoff::Millis>{500ms, 1s, 2s, 3s, 3s}));
    QCOMPARE(backoff.attempts(), 5);
    backoff.reset();
    QVERIFY(backoff.next() == 500ms);
}

QTEST_GUILESS_MAIN(TestLive)
#include "tst_live.moc"
