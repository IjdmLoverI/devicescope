#include "collecting_sink.h"

#include <QtTest>

#include <algorithm>
#include <random>
#include <set>

using namespace ds;

namespace {

// Length and CRC-16.
constexpr std::string_view kWithLength = R"({
  "name": "with length", "byteOrder": "little", "start": "AA 55",
  "length": { "type": "u8", "counts": "payload", "max": 20 },
  "fields": [ { "name": "n", "type": "u16" }, { "name": "v", "type": "i32" } ],
  "checksum": { "type": "crc16-modbus" }
})";

// Fixed size, one start byte, CRC-32: many false starts inside packets.
constexpr std::string_view kFixed = R"({
  "name": "fixed", "byteOrder": "big", "start": "7E",
  "fields": [ { "name": "n", "type": "u16" }, { "name": "v", "type": "f64" } ],
  "checksum": { "type": "crc32", "from": "payload" }
})";

PacketFormat formatFrom(std::string_view json) {
    const FormatResult result = parsePacketFormat(json);
    if (const auto* error = std::get_if<FormatError>(&result)) {
        qFatal("%s", error->english().c_str());
    }
    return std::get<PacketFormat>(result);
}

Bytes join(std::initializer_list<Bytes> parts) {
    Bytes out;
    for (const Bytes& part : parts) {
        out.insert(out.end(), part.begin(), part.end());
    }
    return out;
}

/// What a perfect receiver finds when it sees the whole stream at once: from left to right, the
/// first place where a correct packet starts. Slow and simple on purpose.
std::vector<Bytes> findAll(const PacketFormat& format, ByteView stream) {
    std::vector<Bytes> found;
    std::size_t at = 0;
    while (at < stream.size()) {
        const std::size_t size = format.packetSize(format.fieldsSize());
        if (at + size > stream.size()) {
            break;
        }
        const ByteView piece = stream.subspan(at, size);
        std::vector<double> values;
        for (const Field& field : format.fields) {
            values.push_back(readField(format, field, piece.subspan(format.headerSize())));
        }
        const Bytes expected = encodePacket(format, values);
        if (std::equal(expected.begin(), expected.end(), piece.begin(), piece.end())) {
            found.push_back(expected);
            at += size;
        } else {
            ++at;
        }
    }
    return found;
}

/// The same numbers with every standard library, unlike the std distributions.
class Dice {
public:
    explicit Dice(unsigned seed) : m_engine(seed) {}
    std::size_t roll(std::size_t sides) { return m_engine() % sides; }
    std::uint8_t byte() { return static_cast<std::uint8_t>(m_engine() & 0xFFU); }

private:
    std::mt19937 m_engine;
};

} // namespace

class TestStreamParser : public QObject {
    Q_OBJECT

private slots:
    void findsPacketGivenByteByByte();
    void findsManyPacketsInOneRead();
    void skipsGarbageBetweenPackets();
    void reportsWrongChecksum();
    void findsPacketRightAfterCutOne();
    void findsPacketHiddenBehindFalseLength();
    void reportsImpossibleLengthAtOnce();
    void falseStartInsideBrokenPacketIsNotCounted();
    void keepsStartCutByTheEndOfRead();
    void flushEndsUnfinishedPacket();
    void acceptsLongerPayload();
    void lengthOfWholePacket();
    void rejectsFormatWithoutStart();
    void damagedStreams_data();
    void damagedStreams();

private:
    const PacketFormat m_format = formatFrom(kWithLength);
    const Bytes m_one = encodePacket(m_format, std::vector<double>{1, 1000});
    const Bytes m_two = encodePacket(m_format, std::vector<double>{2, -5});
};

void TestStreamParser::findsPacketGivenByteByByte() {
    StreamParser parser(m_format);
    CollectingSink sink;
    for (std::size_t i = 0; i < m_one.size(); ++i) {
        QCOMPARE(sink.packets.size(), 0U);
        parser.feed(ByteView(m_one).subspan(i, 1), sink);
    }
    QCOMPARE(sink.packets, std::vector<Bytes>{m_one});
    QCOMPARE(readField(m_format, m_format.fields[1], sink.payloads[0]), 1000.0);
    QCOMPARE(parser.pending(), 0U);
}

void TestStreamParser::findsManyPacketsInOneRead() {
    StreamParser parser(m_format);
    CollectingSink sink;
    parser.feed(join({m_one, m_two, m_one}), sink);
    QCOMPARE(sink.packets, (std::vector<Bytes>{m_one, m_two, m_one}));
    QVERIFY(sink.broken.empty() && sink.loose.empty());
}

void TestStreamParser::skipsGarbageBetweenPackets() {
    StreamParser parser(m_format);
    CollectingSink sink;
    parser.feed(join({{0x00, 0xAA}, m_one, {0x55, 0x13}, m_two}), sink);
    QCOMPARE(sink.packets, (std::vector<Bytes>{m_one, m_two}));
    QCOMPARE(sink.loose, (Bytes{0x00, 0xAA, 0x55, 0x13}));
    QVERIFY(sink.broken.empty());
}

void TestStreamParser::reportsWrongChecksum() {
    Bytes damaged = m_one;
    damaged[4] ^= 0x01U;
    StreamParser parser(m_format);
    CollectingSink sink;
    parser.feed(join({damaged, m_two}), sink);
    QCOMPARE(sink.packets, std::vector<Bytes>{m_two});
    QCOMPARE(sink.broken, std::vector<Bytes>{damaged});
    QVERIFY(sink.reasons[0] == BrokenReason::Checksum);
}

void TestStreamParser::findsPacketRightAfterCutOne() {
    for (std::size_t length = 1; length < m_one.size(); ++length) {
        const Bytes cut(m_one.begin(), m_one.begin() + static_cast<std::ptrdiff_t>(length));
        StreamParser parser(m_format);
        CollectingSink sink;
        parser.feed(join({cut, m_two, m_one}), sink);
        QCOMPARE(sink.packets, (std::vector<Bytes>{m_two, m_one}));
        if (length >= 2) {
            QCOMPARE(sink.broken, std::vector<Bytes>{cut});
        }
    }
}

void TestStreamParser::findsPacketHiddenBehindFalseLength() {
    // A false start asks for 20 bytes of payload. The good packets inside must not be lost.
    StreamParser parser(m_format);
    CollectingSink sink;
    parser.feed(join({{0xAA, 0x55, 20}, m_one}), sink);
    QCOMPARE(sink.packets.size(), 0U); // still possible that the long packet is real
    parser.feed(join({m_two, m_one}), sink);
    QCOMPARE(sink.packets, (std::vector<Bytes>{m_one, m_two, m_one}));
    QCOMPARE(sink.broken, (std::vector<Bytes>{{0xAA, 0x55, 20}}));
}

void TestStreamParser::reportsImpossibleLengthAtOnce() {
    for (const std::uint8_t length : {std::uint8_t{5}, std::uint8_t{21}, std::uint8_t{255}}) {
        StreamParser parser(m_format);
        CollectingSink sink;
        parser.feed(Bytes{0xAA, 0x55, length}, sink);
        QCOMPARE(sink.broken.size(), 1U);
        QVERIFY(sink.reasons[0] == BrokenReason::Length);
        QCOMPARE(parser.pending(), 0U);
    }
}

void TestStreamParser::falseStartInsideBrokenPacketIsNotCounted() {
    // The value holds the start bytes; the checksum is wrong.
    Bytes packet{0xAA, 0x55, 6, 1, 0, 0xAA, 0x55, 0x06, 0x00, 0x00, 0x00};
    StreamParser parser(m_format);
    CollectingSink sink;
    parser.feed(join({packet, m_one, m_two}), sink);
    QCOMPARE(sink.packets, (std::vector<Bytes>{m_one, m_two}));
    QCOMPARE(sink.broken, std::vector<Bytes>{packet});
}

void TestStreamParser::keepsStartCutByTheEndOfRead() {
    StreamParser parser(m_format);
    CollectingSink sink;
    parser.feed(Bytes{0x01, 0xAA}, sink);
    QCOMPARE(sink.loose, Bytes{0x01});
    QCOMPARE(parser.pending(), 1U);
    parser.feed(ByteView(m_one).subspan(1), sink);
    QCOMPARE(sink.packets, std::vector<Bytes>{m_one});
}

void TestStreamParser::flushEndsUnfinishedPacket() {
    StreamParser parser(m_format);
    CollectingSink sink;
    // A false start that asks for more than will ever come hides a good packet.
    parser.feed(join({{0xAA, 0x55, 20}, m_one}), sink);
    QVERIFY(sink.packets.empty());
    parser.flush(sink);
    QCOMPARE(sink.packets, std::vector<Bytes>{m_one});
    QCOMPARE(sink.broken.size(), 1U);
    QVERIFY(sink.reasons[0] == BrokenReason::Incomplete);
    QCOMPARE(parser.pending(), 0U);

    // The parser works on after a flush.
    parser.feed(m_two, sink);
    QCOMPARE(sink.packets.back(), m_two);
}

void TestStreamParser::acceptsLongerPayload() {
    // A newer device may add bytes after the fields we know.
    Bytes packet{0xAA, 0x55, 8, 1, 0, 2, 0, 0, 0, 0x77, 0x88};
    appendUnsigned(packet, checksum(ChecksumKind::Crc16Modbus, packet), 2, ByteOrder::Little);
    StreamParser parser(m_format);
    CollectingSink sink;
    parser.feed(packet, sink);
    QCOMPARE(sink.packets, std::vector<Bytes>{packet});
    QCOMPARE(sink.payloads[0].size(), 8U);
    QCOMPARE(readField(m_format, m_format.fields[1], sink.payloads[0]), 2.0);
}

void TestStreamParser::lengthOfWholePacket() {
    const PacketFormat format = formatFrom(R"({
      "name": "whole", "byteOrder": "big", "start": "01",
      "length": { "type": "u16", "counts": "packet", "max": 10 },
      "fields": [ { "name": "a", "type": "u8" } ],
      "checksum": { "type": "sum8", "from": "length" }
    })");
    const Bytes packet = encodePacket(format, std::vector<double>{9});
    QCOMPARE(packet, (Bytes{0x01, 0x00, 0x05, 0x09, 0x0E}));
    StreamParser parser(format);
    CollectingSink sink;
    parser.feed(packet, sink);
    parser.feed(Bytes{0x01, 0x00, 0x04, 0x09, 0x0D}, sink); // shorter than its own fields
    QCOMPARE(sink.packets, std::vector<Bytes>{packet});
    QCOMPARE(sink.broken.size(), 1U);
}

void TestStreamParser::rejectsFormatWithoutStart() {
    // The loader refuses this (see tst_packet_format); the class must be safe on its own too.
    PacketFormat noStart = m_format;
    noStart.start.clear();
    QVERIFY_THROWS_EXCEPTION(std::invalid_argument, StreamParser{noStart});
    QVERIFY_THROWS_EXCEPTION(std::invalid_argument, StreamParser{PacketFormat{}});
}

void TestStreamParser::damagedStreams_data() {
    QTest::addColumn<QByteArray>("json");
    QTest::addColumn<unsigned>("seed");
    for (unsigned seed = 1; seed <= 200; ++seed) {
        const QByteArray name = QByteArray::number(seed);
        QTest::newRow(("length, seed " + name).constData())
            << QByteArray(kWithLength.data()) << seed;
        QTest::newRow(("fixed, seed " + name).constData()) << QByteArray(kFixed.data()) << seed;
    }
}

/// The main promise: whatever happens around it, a packet that arrived whole is found, and no
/// byte disappears or is reported twice.
void TestStreamParser::damagedStreams() {
    QFETCH(QByteArray, json);
    QFETCH(unsigned, seed);
    const PacketFormat format = formatFrom(json.toStdString());
    Dice dice(seed);

    Bytes stream;
    std::vector<Bytes> whole;
    for (int i = 0; i < 200; ++i) {
        Bytes packet = encodePacket(
            format, std::vector<double>{static_cast<double>(i),
                                        static_cast<double>(dice.roll(1'000'000)) - 500'000});
        switch (dice.roll(6)) {
        case 0: { // noise with a taste for start bytes
            const std::size_t count = dice.roll(15);
            for (std::size_t j = 0; j < count; ++j) {
                stream.push_back(dice.roll(3) == 0 ? format.start[dice.roll(format.start.size())]
                                                   : dice.byte());
            }
            break;
        }
        case 1: // cut
            packet.resize(1 + dice.roll(packet.size() - 1));
            stream.insert(stream.end(), packet.begin(), packet.end());
            continue;
        case 2: // one changed byte anywhere, the header too
            packet[dice.roll(packet.size())] ^= static_cast<std::uint8_t>(1 + dice.roll(255));
            stream.insert(stream.end(), packet.begin(), packet.end());
            continue;
        default:
            break;
        }
        stream.insert(stream.end(), packet.begin(), packet.end());
        whole.push_back(std::move(packet));
    }

    StreamParser parser(format);
    CollectingSink sink;
    std::size_t at = 0;
    while (at < stream.size()) {
        const std::size_t piece = std::min(1 + dice.roll(40), stream.size() - at);
        parser.feed(ByteView(stream).subspan(at, piece), sink);
        QVERIFY(parser.pending() < 2 * format.maxPacketSize());
        at += piece;
    }
    parser.flush(sink);
    // Plain checks instead of QCOMPARE: on a failure it would print the whole stream.
    QVERIFY(sink.all == stream);
    QVERIFY(sink.packets == findAll(format, stream));

    // The next byte may by chance be the very one that a cut packet lacks. Such a packet is
    // complete again, but it takes that byte from its neighbour.
    const std::set<Bytes> sent(whole.begin(), whole.end());
    const auto kept = static_cast<std::size_t>(std::ranges::count_if(
        sink.packets, [&](const Bytes& packet) { return sent.contains(packet); }));
    const std::size_t accidents = sink.packets.size() - kept;
    QVERIFY(accidents <= 2);
    QVERIFY(whole.size() - kept <= accidents);
}

QTEST_GUILESS_MAIN(TestStreamParser)
#include "tst_stream_parser.moc"
