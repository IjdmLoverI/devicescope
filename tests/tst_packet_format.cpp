#include "core/packet_format.h"

#include <QtTest>

#include <limits>

using namespace ds;

namespace {

/// A correct description with one part replaced.
QByteArray changed(const char* from, const char* to) {
    QByteArray text = R"({
  "name": "Test",
  "byteOrder": "little",
  "start": "AA 55",
  "length": { "type": "u8", "max": 100 },
  "fields": [
    { "name": "number", "type": "u16", "role": "sequence" },
    { "name": "value", "type": "i16", "scale": 0.1, "min": -5, "max": 5 }
  ],
  "checksum": { "type": "crc32" }
})";
    const qsizetype before = text.size();
    text.replace(from, to);
    if (*from != '\0' && text.size() == before && qstrcmp(from, to) != 0 && !text.contains(to)) {
        qFatal("nothing to replace: %s", from);
    }
    return text;
}

} // namespace

class TestPacketFormat : public QObject {
    Q_OBJECT

private slots:
    void readsAllSettings();
    void examplesAreCorrect_data();
    void examplesAreCorrect();
    void guessesDigits_data();
    void guessesDigits();
    void encodesAndReadsEveryType_data();
    void encodesAndReadsEveryType();
    void stopsAtTheLimitsOfTheType();
    void reportsMistakes_data();
    void reportsMistakes();
    void reportsMissingFile();
    void readsFileWithByteOrderMark();
};

void TestPacketFormat::readsAllSettings() {
    const FormatResult result = parsePacketFormat(R"({
      "name": { "en": "Full", "uk": "Повний" }, "description": "About",
      "byteOrder": "big", "start": "0x01 02",
      "length": { "type": "u16", "counts": "packet", "max": 40 },
      "fields": [
        { "name": "a", "type": "u8" },
        { "name": "b", "type": "f32", "unit": { "en": "V", "uk": "В" },
          "label": { "en": "B en", "uk": "Б" } },
        { "name": "c", "type": "i16", "scale": 0.25, "offset": -3, "label": "C text",
          "min": 1, "max": 2 }
      ],
      "checksum": { "type": "sum16", "byteOrder": "little", "from": "length" }
    })");
    QVERIFY(std::holds_alternative<PacketFormat>(result));
    const auto& format = std::get<PacketFormat>(result);
    QCOMPARE(format.name, std::string("Full"));
    QCOMPARE(format.start, (Bytes{1, 2}));
    QVERIFY(format.order == ByteOrder::Big);
    QCOMPARE(format.length->size, 2U);
    QVERIFY(format.length->counts == LengthCounts::Packet);
    QCOMPARE(format.maxPacketSize(), 2U + 2U + 40U + 2U);
    QCOMPARE(format.fieldsSize(), 7U);
    QCOMPARE(format.fields[0].label, std::string("a"));
    QCOMPARE(format.fields[1].labelUk, std::string("Б"));
    QCOMPARE(format.fields[1].unit, std::string("V"));
    QCOMPARE(format.fields[1].unitUk, std::string("В"));
    QCOMPARE(format.name, std::string("Full"));
    QCOMPARE(format.nameUk, std::string("Повний"));
    QCOMPARE(format.fields[1].decimals, 3);
    QCOMPARE(format.fields[2].labelUk, std::string("C text"));
    QCOMPARE(format.fields[2].decimals, 2);
    QCOMPARE(format.fields[2].position, 5U);
    QCOMPARE(format.fields[2].min.value(), 1.0);
    QVERIFY(format.checksum.order == ByteOrder::Little);
    QVERIFY(format.checksum.from == ChecksumFrom::Length);
    QVERIFY(!format.sequenceIndex());
}

void TestPacketFormat::examplesAreCorrect_data() {
    QTest::addColumn<QByteArray>("file");
    QTest::newRow("weather") << QByteArray("weather-station.json");
    QTest::newRow("motion") << QByteArray("motion-sensor.json");
    QTest::newRow("tank") << QByteArray("water-tank.json");
}

void TestPacketFormat::examplesAreCorrect() {
    QFETCH(QByteArray, file);
    const FormatResult result =
        loadPacketFormat(std::filesystem::path(DS_FORMATS_DIR) / file.constData());
    if (const auto* error = std::get_if<FormatError>(&result)) {
        QFAIL(error->english().c_str());
    }
    const auto& format = std::get<PacketFormat>(result);
    QVERIFY(format.sequenceIndex().has_value());
    QVERIFY(!format.sourceText.empty());
}

void TestPacketFormat::guessesDigits_data() {
    QTest::addColumn<QByteArray>("numbers");
    QTest::addColumn<int>("digits");
    const auto add = [](const char* numbers, int digits) {
        QTest::newRow(numbers) << QByteArray(numbers) << digits;
    };
    add("\"scale\": 1", 0);
    add("\"scale\": 10", 0);
    add("\"scale\": 0.25", 2);
    add("\"scale\": 1.5", 1);
    add("\"scale\": -0.001", 3);
    add("\"scale\": 0.00390625", 6);
    add("\"scale\": 2, \"offset\": -273.15", 2);
    add("\"scale\": 0.25, \"decimals\": 0", 0);
}

void TestPacketFormat::guessesDigits() {
    QFETCH(QByteArray, numbers);
    QFETCH(int, digits);
    const FormatResult result = parsePacketFormat(
        R"({ "name": "x", "start": "01", "byteOrder": "big",
             "fields": [ { "name": "a", "type": "i16", )" +
        numbers.toStdString() + " } ] }");
    QVERIFY(std::holds_alternative<PacketFormat>(result));
    QCOMPARE(std::get<PacketFormat>(result).fields[0].decimals, digits);
}

void TestPacketFormat::encodesAndReadsEveryType_data() {
    QTest::addColumn<QByteArray>("type");
    QTest::addColumn<double>("value");
    for (const char* order : {"little", "big"}) {
        const auto add = [order](const char* type, double value) {
            QTest::addRow("%s %s", type, order) << QByteArray(type) << value;
        };
        add("u8", 200);
        add("i8", -100);
        add("u16", 60000);
        add("i16", -30000);
        add("u32", 4e9);
        add("i32", -2e9);
        add("u64", 9007199254740992.0);
        add("i64", -9007199254740992.0);
        add("f32", -0.15625);
        add("f64", 1.0 / 3);
        add("bool", 1);
    }
}

void TestPacketFormat::encodesAndReadsEveryType() {
    QFETCH(QByteArray, type);
    QFETCH(double, value);
    const bool big = QByteArray(QTest::currentDataTag()).endsWith("big");
    const std::string json = R"({ "name": "x", "start": "01", "byteOrder": ")" +
                             std::string(big ? "big" : "little") +
                             R"(", "fields": [ { "name": "pad", "type": "u8" },
                                 { "name": "v", "type": ")" +
                             type.toStdString() + R"(" } ] })";
    const FormatResult result = parsePacketFormat(json);
    QVERIFY(std::holds_alternative<PacketFormat>(result));
    const auto& format = std::get<PacketFormat>(result);
    const Bytes packet = encodePacket(format, std::vector<double>{7, value});
    QCOMPARE(packet.size(), format.packetSize(format.fieldsSize()));
    const ByteView payload = ByteView(packet).subspan(1);
    QCOMPARE(readField(format, format.fields[0], payload), 7.0);
    QCOMPARE(readField(format, format.fields[1], payload), value);
}

void TestPacketFormat::stopsAtTheLimitsOfTheType() {
    const auto format = std::get<PacketFormat>(parsePacketFormat(
        R"({ "name": "x", "start": "01", "byteOrder": "big",
             "fields": [ { "name": "a", "type": "u8" }, { "name": "b", "type": "i64" } ] })"));
    const double nan = std::numeric_limits<double>::quiet_NaN();
    QCOMPARE(encodePacket(format, std::vector<double>{999, 1e300}),
             (Bytes{1, 0xFF, 0x7F, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF}));
    QCOMPARE(encodePacket(format, std::vector<double>{-1, nan}),
             (Bytes{1, 0, 0, 0, 0, 0, 0, 0, 0, 0}));
}

void TestPacketFormat::reportsMistakes_data() {
    QTest::addColumn<QByteArray>("json");
    QTest::addColumn<QByteArray>("expected");
    const auto add = [](const char* name, const QByteArray& json, const char* expected) {
        QTest::newRow(name) << json << QByteArray(expected);
    };
    add("no comma", changed("\"Test\",", "\"Test\""), "line 3, column 13: This is not valid JSON");
    add("number too large", changed("\"max\": 100", "\"max\": 1e999"),
        "line 5, column 40: This number is too large");
    add("setting written twice", changed("\"max\": 100", "\"max\": 100, \"max\": 90"),
        "line 5, column 41: The setting \"max\" is written twice");
    add("empty file", QByteArray(), "line 1, column 1: This is not valid JSON");
    add("not an object", QByteArray(" [1]"), "line 1, column 2: An object { } is expected");
    add("unknown setting", changed("\"max\": 100", "\"most\": 100"),
        "line 5, column 29, length.most: Unknown setting \"most\". Allowed here: type, counts, "
        "max");
    add("no longest packet", changed("\"type\": \"u8\", \"max\": 100", "\"type\": \"u8\""),
        "line 5, column 13, length: The setting \"max\" is missing");
    add("missing setting", changed("\"start\": \"AA 55\",", ""),
        "line 1, column 1: The setting \"start\" is missing");
    add("bad type", changed("\"i16\"", "\"int16\""),
        "line 8, column 32, fields[1].type: Unknown value \"int16\". Allowed: u8, i8, u16");
    add("bad hex", changed("AA 55", "AA 5X"), "line 4, column 17, start: \"AA 5X\" is not a row");
    add("no start", changed("AA 55", ""), "line 4, column 12, start: From 1 to 8 start bytes");
    add("name used twice", changed("\"value\"", "\"number\""),
        "line 8, column 15, fields[1].name: The name \"number\" is used twice");
    add("limits crossed", changed("\"max\": 5", "\"max\": -7.5"),
        "line 8, column 71, fields[1].max: The maximum -7.5 is below the minimum -5");
    add("zero scale", changed("0.1", "0"), "fields[1].scale: The scale must not be zero");
    add("text for number", changed("0.1", "\"0.1\""), "fields[1].scale: A number is expected");
    add("number for text", changed("\"Test\"", "5"), "line 2, column 11, name: A text is expected");
    add("empty name", changed("\"Test\"", "\"\""), "name: The name must not be empty");
    add("bad checksum", changed("crc32", "md5"),
        "line 10, column 25, checksum.type: Unknown value \"md5\". Allowed: none, sum8");
    add("bad order", changed("little", "middle"), "byteOrder: Unknown value \"middle\"");
    add("max below fields", changed("100", "3"),
        "length.max: A whole number from 4 to 4096 is expected");
    add("negative max", changed("100", "-1"), "length.max: A whole number from 4 to 4096");
    add("one byte is short", changed("100", "300"),
        "length.type: The packet is too long for a length of one byte");
    add("fraction as number", changed("\"u16\"", "\"f32\""),
        "fields[0].role: A packet number must have a whole number type");
    add("two numbers", changed("\"i16\"", "\"i16\", \"role\": \"sequence\""),
        "fields[1].role: Only one field can be the packet number");
    add("ukrainian text before", changed("\"Test\"", "\"Тест\", \"x\": 1"),
        "line 2, column 19, x: Unknown setting");
    add("no fields", QByteArray(R"({"name":"a","byteOrder":"big","start":"1F","fields":[]})"),
        "fields: A list [ ] of 1 to 64 fields is expected");
}

void TestPacketFormat::reportsMistakes() {
    QFETCH(QByteArray, json);
    QFETCH(QByteArray, expected);
    const FormatResult result = parsePacketFormat(json.toStdString());
    QVERIFY(std::holds_alternative<FormatError>(result));
    const QByteArray text = QByteArray::fromStdString(std::get<FormatError>(result).english());
    QVERIFY2(text.contains(expected), text.constData());
}

void TestPacketFormat::reportsMissingFile() {
    const FormatResult result = loadPacketFormat("no-such-file.json");
    QCOMPARE(std::get<FormatError>(result).english(), std::string("Cannot open the file"));
}

void TestPacketFormat::readsFileWithByteOrderMark() {
    QTemporaryFile file;
    QVERIFY(file.open());
    file.write("\xEF\xBB\xBF" + changed("", ""));
    file.close();
    const FormatResult result = loadPacketFormat(file.filesystemFileName());
    QVERIFY(std::holds_alternative<PacketFormat>(result));
}

QTEST_GUILESS_MAIN(TestPacketFormat)
#include "tst_packet_format.moc"
