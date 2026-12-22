#include "collecting_sink.h"
#include "core/device_simulator.h"
#include "core/sequence_tracker.h"

#include <QtTest>

using namespace ds;
using namespace std::chrono_literals;

namespace {

PacketFormat example(const char* file) {
    const FormatResult result = loadPacketFormat(std::filesystem::path(DS_FORMATS_DIR) / file);
    if (const auto* error = std::get_if<FormatError>(&result)) {
        qFatal("%s: %s", file, error->english().c_str());
    }
    return std::get<PacketFormat>(result);
}

std::string textAfter(DeviceSimulator& device, std::chrono::microseconds time) {
    std::string out;
    for (const Bytes& piece : device.advance(time)) {
        out.append(piece.begin(), piece.end());
    }
    return out;
}

} // namespace

class TestDeviceSimulator : public QObject {
    Q_OBJECT

private slots:
    void keepsTheRate();
    void sameSeedGivesSameBytes();
    void cleanLineGivesOnlyGoodPackets_data();
    void cleanLineGivesOnlyGoodPackets();
    void faultsAreFoundByTheParser_data();
    void faultsAreFoundByTheParser();
    void leavesTheLimitWhenAsked();
    void answersCommands();
    void slowAnswerDoesNotHoldOthers();
};

void TestDeviceSimulator::keepsTheRate() {
    DeviceSimulator device(example("weather-station.json"), {.packetsPerSecond = 33});
    for (int i = 0; i < 1000; ++i) {
        [[maybe_unused]] const auto pieces = device.advance(10ms);
    }
    QVERIFY(device.truth().good >= 329 && device.truth().good <= 330);
}

void TestDeviceSimulator::sameSeedGivesSameBytes() {
    const SimulatorConfig config{.packetsPerSecond = 100,
                                 .seed = 7,
                                 .faults = {.noise = 0.2, .cut = 0.1, .badChecksum = 0.1}};
    DeviceSimulator first(example("weather-station.json"), config);
    DeviceSimulator second(example("weather-station.json"), config);
    QCOMPARE(first.advance(2s), second.advance(2s));
}

void TestDeviceSimulator::cleanLineGivesOnlyGoodPackets_data() {
    QTest::addColumn<QByteArray>("file");
    QTest::newRow("weather") << QByteArray("weather-station.json");
    QTest::newRow("motion") << QByteArray("motion-sensor.json");
    QTest::newRow("tank") << QByteArray("water-tank.json");
}

void TestDeviceSimulator::cleanLineGivesOnlyGoodPackets() {
    QFETCH(QByteArray, file);
    const PacketFormat format = example(file.constData());
    DeviceSimulator device(format, {.packetsPerSecond = 1000, .faults = {.shuffledReads = true}});
    StreamParser parser(format);
    CollectingSink sink;
    for (int i = 0; i < 100; ++i) {
        for (const Bytes& piece : device.advance(10ms)) {
            parser.feed(piece, sink);
        }
    }
    // The last bytes may still wait inside the simulator, up to the size of its longest piece.
    const std::size_t missing = device.truth().good - sink.packets.size();
    QVERIFY(missing * format.packetSize(format.fieldsSize()) <= 2 * format.maxPacketSize());
    QVERIFY(sink.packets.size() > 950);
    QVERIFY(sink.broken.empty());
    QVERIFY(sink.loose.empty());

    const std::size_t number = format.sequenceIndex().value();
    SequenceTracker tracker(fieldSize(format.fields[number].type));
    for (const Bytes& payload : sink.payloads) {
        tracker.next(readFieldBits(format, format.fields[number], payload));
        for (const Field& field : format.fields) {
            const double value = readField(format, field, payload);
            QVERIFY2(!field.min || value >= *field.min, field.name.c_str());
            QVERIFY2(!field.max || value <= *field.max, field.name.c_str());
        }
    }
    QCOMPARE(tracker.lost(), 0U);
    QCOMPARE(tracker.jumps(), 0U);
}

void TestDeviceSimulator::faultsAreFoundByTheParser_data() {
    cleanLineGivesOnlyGoodPackets_data();
}

void TestDeviceSimulator::faultsAreFoundByTheParser() {
    QFETCH(QByteArray, file);
    const PacketFormat format = example(file.constData());
    DeviceSimulator device(format, {.packetsPerSecond = 1000,
                                    .seed = 42,
                                    .faults = {.noise = 0.05, .cut = 0.05, .badChecksum = 0.05}});
    StreamParser parser(format);
    CollectingSink sink;
    for (const Bytes& piece : device.advance(10s)) {
        parser.feed(piece, sink);
    }
    parser.flush(sink);
    const auto& truth = device.truth();
    QVERIFY(truth.cut > 300 && truth.damaged > 300 && truth.noiseBytes > 1000);
    QCOMPARE(sink.packets.size(), truth.good);
    QVERIFY(sink.broken.size() >= truth.damaged);

    const std::size_t number = format.sequenceIndex().value();
    SequenceTracker tracker(fieldSize(format.fields[number].type));
    for (const Bytes& payload : sink.payloads) {
        tracker.next(readFieldBits(format, format.fields[number], payload));
    }
    // The very first and the very last packets have no neighbour to show a gap.
    const std::uint64_t bad = truth.cut + truth.damaged;
    QVERIFY2(tracker.lost() <= bad && tracker.lost() + 5 >= bad,
             qPrintable(QStringLiteral("%1 of %2").arg(tracker.lost()).arg(bad)));
}

void TestDeviceSimulator::leavesTheLimitWhenAsked() {
    const PacketFormat format = example("weather-station.json");
    DeviceSimulator device(format, {.packetsPerSecond = 10, .leaveLimits = true});
    StreamParser parser(format);
    CollectingSink sink;
    for (const Bytes& piece : device.advance(20s)) {
        parser.feed(piece, sink);
    }
    const auto outside = std::ranges::count_if(sink.payloads, [&](const Bytes& payload) {
        return readField(format, format.fields[1], payload) > *format.fields[1].max;
    });
    QVERIFY(outside >= 25 && outside <= 35); // three seconds of every twenty
}

void TestDeviceSimulator::answersCommands() {
    DeviceSimulator device(example("weather-station.json"), {.packetsPerSecond = 0});
    device.write(asBytes("PI"));
    QCOMPARE(textAfter(device, 1ms), std::string());
    device.write(asBytes("NG\r\n@17 PING\nRATE 50\nRATE\nRATE 0\nHELLO\n"));
    QCOMPARE(textAfter(device, 0ms),
             std::string("PONG\r\n@17 PONG\r\nRATE 50\r\nRATE 50\r\nERR rate must be 1..1000\r\n"
                         "ERR unknown command\r\n"));
    QCOMPARE(device.packetsPerSecond(), 50.0);
}

void TestDeviceSimulator::slowAnswerDoesNotHoldOthers() {
    DeviceSimulator device(example("weather-station.json"), {.packetsPerSecond = 0});
    device.write(asBytes("SLOW\nPING\n"));
    QCOMPARE(textAfter(device, 2999ms), std::string("PONG\r\n"));
    QCOMPARE(textAfter(device, 1ms), std::string("SLOW DONE\r\n"));
}

QTEST_GUILESS_MAIN(TestDeviceSimulator)
#include "tst_device_simulator.moc"
