#include "core/bytes.h"
#include "core/checksum.h"
#include "core/sequence_tracker.h"

#include <QtTest>

using namespace ds;

class TestBytes : public QObject {
    Q_OBJECT

private slots:
    void readsAndWritesBothByteOrders();
    void parsesHexText_data();
    void parsesHexText();
    void reportsPlaceOfBadHex_data();
    void reportsPlaceOfBadHex();
    void showsBytes();
    void matchesPublishedChecksums_data();
    void matchesPublishedChecksums();
    void countsLostPackets();
    void doesNotCountRestartAsLoss();
    void swappedPacketsAreNotLost();
    void forgetsNumberAfterReconnect();
};

void TestBytes::readsAndWritesBothByteOrders() {
    const Bytes bytes{0x12, 0x34, 0x56};
    QCOMPARE(readUnsigned(bytes, ByteOrder::Big), 0x123456U);
    QCOMPARE(readUnsigned(bytes, ByteOrder::Little), 0x563412U);
    Bytes out;
    appendUnsigned(out, 0x123456, 3, ByteOrder::Big);
    appendUnsigned(out, 0x563412, 3, ByteOrder::Little);
    QCOMPARE(out, (Bytes{0x12, 0x34, 0x56, 0x12, 0x34, 0x56}));
}

void TestBytes::parsesHexText_data() {
    QTest::addColumn<QByteArray>("text");
    QTest::addColumn<QByteArray>("bytes");
    QTest::newRow("spaces") << QByteArray("AA 55 0f") << QByteArray::fromHex("AA550F");
    QTest::newRow("together") << QByteArray("AA550f") << QByteArray::fromHex("AA550F");
    QTest::newRow("prefixes") << QByteArray(" 0xAA,0x55\t0X0F ") << QByteArray::fromHex("AA550F");
    QTest::newRow("empty") << QByteArray("  ") << QByteArray();
}

void TestBytes::parsesHexText() {
    QFETCH(QByteArray, text);
    QFETCH(QByteArray, bytes);
    const HexResult result = parseHex(text.toStdString());
    QVERIFY(result.ok);
    QCOMPARE(QByteArray(reinterpret_cast<const char*>(result.bytes.data()),
                        static_cast<qsizetype>(result.bytes.size())),
             bytes);
}

void TestBytes::reportsPlaceOfBadHex_data() {
    QTest::addColumn<QByteArray>("text");
    QTest::addColumn<int>("at");
    QTest::newRow("letter") << QByteArray("AA G5") << 3;
    QTest::newRow("second letter") << QByteArray("AA 5G") << 4;
    QTest::newRow("half a byte") << QByteArray("AA 5") << 4;
    QTest::newRow("half before space") << QByteArray("A 55") << 1;
    QTest::newRow("only prefix") << QByteArray("0x") << 2;
}

void TestBytes::reportsPlaceOfBadHex() {
    QFETCH(QByteArray, text);
    QFETCH(int, at);
    const HexResult result = parseHex(text.toStdString());
    QVERIFY(!result.ok);
    QCOMPARE(static_cast<int>(result.errorAt), at);
}

void TestBytes::showsBytes() {
    const Bytes bytes{0x41, 0x00, 0xFF};
    QCOMPARE(toHex(bytes), std::string("41 00 FF"));
    QCOMPARE(toBinary(bytes), std::string("01000001 00000000 11111111"));
    QCOMPARE(toPrintable(bytes), std::string("A.."));
}

void TestBytes::matchesPublishedChecksums_data() {
    QTest::addColumn<QByteArray>("name");
    QTest::addColumn<uint>("expected");
    // The check values of the CRC catalogue: the checksum of the text "123456789".
    QTest::newRow("modbus") << QByteArray("crc16-modbus") << 0x4B37U;
    QTest::newRow("ccitt-false") << QByteArray("crc16-ccitt-false") << 0x29B1U;
    QTest::newRow("xmodem") << QByteArray("crc16-xmodem") << 0x31C3U;
    QTest::newRow("kermit") << QByteArray("crc16-kermit") << 0x2189U;
    QTest::newRow("crc32") << QByteArray("crc32") << 0xCBF43926U;
    QTest::newRow("sum8") << QByteArray("sum8") << 0xDDU;
    QTest::newRow("sum16") << QByteArray("sum16") << 0x01DDU;
    QTest::newRow("none") << QByteArray("none") << 0U;
}

void TestBytes::matchesPublishedChecksums() {
    QFETCH(QByteArray, name);
    QFETCH(uint, expected);
    const auto kind = checksumFromName(name.toStdString());
    QVERIFY(kind.has_value());
    QCOMPARE(checksum(*kind, asBytes("123456789")), expected);
}

namespace {

/// Gives all the numbers to a new tracker.
SequenceTracker tracked(std::size_t bytes, std::initializer_list<std::uint64_t> numbers) {
    SequenceTracker tracker(bytes);
    for (const std::uint64_t number : numbers) {
        tracker.next(number);
    }
    return tracker;
}

} // namespace

void TestBytes::countsLostPackets() {
    const SequenceTracker tracker = tracked(1, {253, 254, 2, 3}); // across the end of the byte
    QCOMPARE(tracker.lost(), 3U);                                 // 255, 0 and 1
    QCOMPARE(tracker.jumps(), 0U);
}

void TestBytes::doesNotCountRestartAsLoss() {
    // The device started again; the same packet twice; too far to be a loss.
    const SequenceTracker far = tracked(4, {500'000, 0, 0, 900'000});
    QCOMPARE(far.lost(), 0U);
    QCOMPARE(far.jumps(), 3U);
    // With one byte a restart from a high number looks exactly like a loss. This is a known limit,
    // named in the README; see there before changing the number.
    QCOMPARE(tracked(1, {199, 200, 0, 1, 2}).lost(), 55U);
    // A restart after only a few packets is a small step back.
    const SequenceTracker near = tracked(2, {48, 49, 50, 0, 1, 2, 4});
    QCOMPARE(near.lost(), 1U); // the 3, and nothing for the restart
    QCOMPARE(near.jumps(), 1U);
}

void TestBytes::swappedPacketsAreNotLost() {
    for (const auto& numbers : {std::initializer_list<std::uint64_t>{1, 2, 4, 3, 5, 6},
                                std::initializer_list<std::uint64_t>{1, 5, 2, 4, 3, 6},
                                std::initializer_list<std::uint64_t>{255, 1, 0, 2}}) {
        const SequenceTracker tracker = tracked(1, numbers);
        QCOMPARE(tracker.lost(), 0U);
        QCOMPARE(tracker.jumps(), 0U);
    }
    // A repeated packet is not a loss either.
    const SequenceTracker repeated = tracked(2, {1, 2, 3, 2, 4, 5, 5, 6});
    QCOMPARE(repeated.lost(), 0U);
    QCOMPARE(repeated.jumps(), 2U);
    // One late, one really lost.
    QCOMPARE(tracked(2, {1, 4, 2, 5, 6}).lost(), 1U);
    // A number that was missing long ago is used again after the end of the byte.
    SequenceTracker around(1);
    for (int i = 0; i < 1000; ++i) {
        if (i != 5) {
            around.next(static_cast<std::uint64_t>(i % 256));
        }
    }
    QCOMPARE(around.lost(), 1U);
}

void TestBytes::forgetsNumberAfterReconnect() {
    SequenceTracker tracker(2);
    tracker.next(10);
    tracker.reset();
    tracker.next(200);
    QCOMPARE(tracker.lost(), 0U);
}

QTEST_GUILESS_MAIN(TestBytes)
#include "tst_bytes.moc"
