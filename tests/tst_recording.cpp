// Recording, a crash in the middle of it, replay and export.
#include "engine/engine.h"
#include "engine/exporter.h"

#include <QProcess>
#include <QtTest>

#include <clocale>
#include <cstdio>

using namespace ds;
using namespace std::chrono_literals;

namespace {

PacketFormat weather() {
    return std::get<PacketFormat>(
        loadPacketFormat(std::filesystem::path(DS_FORMATS_DIR) / "weather-station.json"));
}

SessionInfo infoFor(const PacketFormat& format) {
    SessionInfo info;
    info.startedMs = 1'800'000'000'000;
    info.source = QStringLiteral("test");
    info.formatName = QString::fromStdString(format.name);
    info.formatJson = QByteArray::fromStdString(format.sourceText);
    return info;
}

QByteArray numbered(int number) {
    static const PacketFormat format = weather();
    const Bytes bytes = encodePacket(
        format, std::vector<double>{static_cast<double>(number), 20.5, 40, 1000, 3.25, 1});
    return {reinterpret_cast<const char*>(bytes.data()), static_cast<qsizetype>(bytes.size())};
}

bool noStop(double /*part*/) {
    return true;
}

/// Creating a new file takes long on a busy disk, so the test waits for the first portion.
bool hasSavedData(const QString& file) {
    if (!QFile::exists(file)) {
        return false;
    }
    Database database(file);
    if (!database.open()) {
        return false;
    }
    const auto sessions = database.sessions();
    return !sessions.empty() && sessions[0].bytes > 0;
}

/// Runs as a child process: records a packet every millisecond and says how many there were,
/// until somebody kills it.
int recordForever(const QString& file) {
    Recorder recorder(file, infoFor(weather()), Micros(0));
    const auto start = std::chrono::steady_clock::now();
    for (int i = 0;; ++i) {
        std::this_thread::sleep_until(start + std::chrono::milliseconds(i));
        recorder.add(std::chrono::milliseconds(i), RecordKind::Received, numbered(i % 65536));
        if (i % 50 == 49) {
            std::printf("%d\n", i + 1);
            std::fflush(stdout);
        }
    }
}

} // namespace

class TestRecording : public QObject {
    Q_OBJECT

private slots:
    void init();

    void recordsEverythingInOrder();
    void survivesKill();
    void failsWithReason();
    void diskFullStopsOnlyTheRecording();
    void slowDiskIsReported();
    void rejectsFileOfNewerVersion();

    void replayGivesTheSameValues_data();
    void replayGivesTheSameValues();
    void replayKeepsTheSpeed();
    void replayReportsMissingSession();

    void exportsCsv();
    void exportsWorkbook();
    void exportCanBeCancelled();
    void exportReportsBadTarget();

private:
    [[nodiscard]] QString path(const char* name) const {
        return m_dir->filePath(QString::fromUtf8(name));
    }
    /// A short session with one damaged packet and one event.
    qint64 makeSession(int packets);

    std::unique_ptr<QTemporaryDir> m_dir;
    QString m_file;
};

void TestRecording::init() {
    // Letters outside of ASCII: such folders are common and easy to break.
    m_dir = std::make_unique<QTemporaryDir>(QDir::tempPath() + QStringLiteral("/запис-XXXXXX"));
    QVERIFY(m_dir->isValid());
    m_file = path("sessions.sqlite");
}

qint64 TestRecording::makeSession(int packets) {
    Recorder recorder(m_file, infoFor(weather()), Micros(0));
    for (int i = 0; i < packets; ++i) {
        QByteArray bytes = numbered(i);
        if (i == 5) {
            bytes[6] = static_cast<char>(bytes[6] ^ 1);
        }
        recorder.add(100ms * i, RecordKind::Received, bytes);
    }
    recorder.addEvent({1s, 1'800'000'001'000, EventKind::Limit, Message("above, \"limit\"")});
    recorder.add(1s, RecordKind::Sent, "PING");
    recorder.finish();
    while (recorder.active()) {
        std::this_thread::sleep_for(5ms);
    }
    return recorder.status().session;
}

void TestRecording::recordsEverythingInOrder() {
    const qint64 id = makeSession(1500);
    Database database(m_file);
    QVERIFY(database.open());
    const auto info = database.session(id);
    QVERIFY(info.has_value());
    QVERIFY(info->closed);
    QCOMPARE(info->bytes, 1500 * numbered(0).size());
    QVERIFY(info->length == 149'900ms);
    std::vector<Record> all;
    qint64 last = 0;
    for (;;) {
        const auto page = database.records(id, last, 400);
        if (page.empty()) {
            break;
        }
        last = page.back().id;
        all.insert(all.end(), page.begin(), page.end());
    }
    QCOMPARE(all.size(), 1501U);
    QCOMPARE(all[700].bytes, numbered(700));
    QVERIFY(all[700].at == 70s);
    QVERIFY(all.back().kind == RecordKind::Sent);
    QCOMPARE(database.events(id).size(), 1U);
}

void TestRecording::survivesKill() {
    QProcess child;
    child.start(QCoreApplication::applicationFilePath(), {QStringLiteral("--record"), m_file});
    QVERIFY(child.waitForStarted());
    int given = 0;
    // At least two seconds of work after the first saved portion, then a kill in the middle of it.
    int savedAt = 0;
    while (savedAt == 0 || given < savedAt + 2000) {
        QVERIFY(child.waitForReadyRead(20'000));
        while (child.canReadLine()) {
            given = child.readLine().trimmed().toInt();
        }
        if (savedAt == 0 && hasSavedData(m_file)) {
            savedAt = given;
        }
    }
    child.kill();
    QVERIFY(child.waitForFinished());

    Database database(m_file);
    QVERIFY2(database.open(), qPrintable(database.error()));
    const auto sessions = database.sessions();
    QCOMPARE(sessions.size(), 1U);
    QVERIFY(!sessions[0].closed);
    qint64 bytes = 0;
    qint64 last = 0;
    int number = 0;
    for (;;) {
        const auto page = database.records(sessions[0].id, last, 1000);
        if (page.empty()) {
            break;
        }
        for (const Record& record : page) {
            QCOMPARE(record.bytes, numbered(number++ % 65536)); // no holes inside
            bytes += record.bytes.size();
        }
        last = page.back().id;
    }
    QCOMPARE(bytes, sessions[0].bytes); // the totals belong to the same portion
    // A packet came every millisecond, so this is the lost time in milliseconds. The design says
    // "about a quarter of a second"; a busy test machine gets more.
    qInfo("given %d, saved %d", given, number);
    QVERIFY2(given - number < 1000, qPrintable(QString::number(given - number)));

    const ExportResult result =
        exportSession(m_file, sessions[0].id, path("after-crash.csv"), false, noStop);
    QVERIFY2(result.ok, qPrintable(result.error));
    QCOMPARE(result.rows, number);
}

void TestRecording::failsWithReason() {
    QVERIFY(QDir().mkpath(m_file)); // a folder in the place of the file
    const Recorder recorder(m_file, infoFor(weather()), Micros(0));
    QTRY_VERIFY(!recorder.active());
    QVERIFY(recorder.status().state == RecorderStatus::State::Failed);
    QVERIFY(!recorder.status().error.isEmpty());
}

void TestRecording::diskFullStopsOnlyTheRecording() {
    {
        Database database(m_file);
        QVERIFY(database.open());
        // The same answer that SQLite gives without space on the disk.
        QVERIFY(database.run(
            QStringLiteral("CREATE TRIGGER no_space BEFORE INSERT ON records"
                           " WHEN (SELECT count(*) FROM records) >= 20"
                           " BEGIN SELECT RAISE(ABORT, 'database or disk is full'); END")));
    }
    Engine engine;
    engine.start(SimulatorSettings{.device = {.packetsPerSecond = 500}}, weather(), {});
    engine.startRecording(m_file);
    QTRY_VERIFY(engine.recording()->state == RecorderStatus::State::Failed);
    QVERIFY(engine.recording()->error.contains(QLatin1String("disk is full")));
    const auto hasEvent = [&engine] {
        const auto events = engine.store()->eventsAfter(0);
        return std::ranges::any_of(events, [](const NumberedEvent& item) {
            return item.event.message.english().starts_with("The recording stopped: ");
        });
    };
    QTRY_VERIFY(hasEvent());
    const std::uint64_t before = engine.store()->status().counters.good;
    QTRY_VERIFY(engine.store()->status().counters.good > before + 20);

    // The file stays readable.
    Database database(m_file);
    QVERIFY(database.open());
    QCOMPARE(database.sessions().size(), 1U);
}

void TestRecording::slowDiskIsReported() {
    Recorder recorder(m_file, infoFor(weather()), Micros(0), 20'000);
    const QByteArray piece(1000, 'x');
    for (int i = 0; i < 2000; ++i) { // much more than the queue holds before the first save
        recorder.add(Micros(i), RecordKind::Received, piece);
    }
    recorder.finish();
    QTRY_VERIFY(!recorder.active());
    const RecorderStatus status = recorder.status();
    QVERIFY(status.dropped > 0);
    QCOMPARE(status.bytes + status.dropped, 2000 * 1000);
    Database database(m_file);
    QVERIFY(database.open());
    const auto events = database.events(status.session);
    QVERIFY(!events.empty());
    qint64 reported = 0;
    for (const StoredEvent& event : events) {
        QVERIFY(event.text.endsWith(QLatin1String("not recorded: the disk is too slow")));
        reported += event.text.section(QLatin1Char(' '), 0, 0).toLongLong();
    }
    QCOMPARE(reported, status.dropped);
}

void TestRecording::rejectsFileOfNewerVersion() {
    {
        Database database(m_file);
        QVERIFY(database.open());
        QVERIFY(database.run(QStringLiteral("PRAGMA user_version=99")));
    }
    Database database(m_file);
    QVERIFY(!database.open());
    QVERIFY(database.error().contains(QLatin1String("newer version")));
}

void TestRecording::replayGivesTheSameValues_data() {
    QTest::addColumn<bool>("reconnects");
    QTest::newRow("one connection") << false;
    QTest::newRow("with reconnects") << true;
}

void TestRecording::replayGivesTheSameValues() {
    QFETCH(bool, reconnects);
    SimulatorSettings settings{
        .device = {
            .packetsPerSecond = 400,
            .seed = 5,
            .faults = {.noise = 0.05, .cut = 0.05, .badChecksum = 0.05, .shuffledReads = true}}};
    settings.disconnectAfter = reconnects ? 400ms : 0ms;
    LinkPolicy policy;
    policy.firstPause = 50ms;
    std::atomic<bool> go = false;
    Engine engine;
    engine.start(
        [factory = sourceFactory(settings, weather()), &go]() -> std::unique_ptr<Source> {
            // The first byte must be in the recording, so the device waits for the recorder.
            while (!go) {
                std::this_thread::sleep_for(1ms);
            }
            return factory();
        },
        weather(), policy, QStringLiteral("simulator"), 0);
    engine.startRecording(m_file);
    go = true;
    QTRY_VERIFY_WITH_TIMEOUT(engine.store()->status().counters.good > 600, 10'000);
    engine.stop();
    QTRY_VERIFY(engine.recording()->state == RecorderStatus::State::Finished);
    const qint64 id = engine.recording()->session;
    const auto live = engine.store();

    engine.start(ReplaySettings{.database = m_file, .session = id, .speed = 0}, weather(), {});
    QTRY_COMPARE(engine.store()->status().state, LinkState::Ended);
    const auto replay = engine.store();
    // The recorder stops a moment before the receiver, so the live view may have a little more.
    // Everything up to there must be equal.
    const auto entriesOf = [](const LiveStore& store) {
        std::vector<Bytes> result;
        for (const NumberedLogEntry& item : store.logAfter(0, SIZE_MAX)) {
            result.push_back(item.entry.bytes);
        }
        return result;
    };
    const std::vector<Bytes> before = entriesOf(*live);
    const std::vector<Bytes> after = entriesOf(*replay);
    QVERIFY(after.size() > 600 && after.size() <= before.size() + 1);
    // The last entries may be cut at different places.
    const auto common = static_cast<std::ptrdiff_t>(after.size() - 3);
    QVERIFY(std::equal(after.begin(), after.begin() + common, before.begin()));
    QVERIFY(replay->status().counters.broken > 20);
}

void TestRecording::replayKeepsTheSpeed() {
    const qint64 id = makeSession(21); // two seconds
    Engine engine;
    QElapsedTimer timer;
    timer.start();
    engine.start(ReplaySettings{.database = m_file, .session = id, .startedMs = 1000, .speed = 4},
                 weather(), {});
    QTRY_VERIFY(engine.store()->status().counters.good >= 5);
    QTRY_COMPARE(engine.store()->status().state, LinkState::Ended);
    QVERIFY2(timer.elapsed() >= 480, qPrintable(QString::number(timer.elapsed())));
    QCOMPARE(engine.store()->status().counters.good, 20U);
    QCOMPARE(engine.store()->status().counters.broken, 1U);
    QCOMPARE(engine.store()->status().counters.bytesOut, 4U);
    QVERIFY(engine.store()->now() >= 1s);
    QCOMPARE(engine.store()->wallMsAt(2s), 3000);
}

void TestRecording::replayReportsMissingSession() {
    LinkPolicy policy;
    policy.firstPause = 10s;
    Engine engine;
    engine.start(ReplaySettings{.database = m_file, .session = 77}, weather(), policy);
    QTRY_COMPARE(engine.store()->status().state, LinkState::Waiting);
    QCOMPARE(engine.store()->status().detail.english(),
             std::string("The recorded session was not found"));
}

void TestRecording::exportsCsv() {
    const qint64 id = makeSession(12);
    const QString target = path("дані.csv");
    double part = 0;
    const ExportResult result = exportSession(m_file, id, target, true, [&part](double now) {
        part = now;
        return true;
    });
    QVERIFY2(result.ok, qPrintable(result.error));
    QCOMPARE(result.rows, 11); // one packet of twelve is damaged
    QVERIFY(part > 0.8);
    QFile file(target);
    QVERIFY(file.open(QIODevice::ReadOnly));
    const QByteArray mark("\xEF\xBB\xBF");
    QCOMPARE(file.read(3), mark);
    const QList<QByteArray> lines = file.readAll().split('\n');
    QCOMPARE(lines.size(), 13);
    QCOMPARE(QString::fromUtf8(lines[0].trimmed()),
             QStringLiteral("time,seconds,Номер пакета,\"Температура, °C\",\"Вологість, %\","
                            "\"Тиск, hPa\",\"Швидкість вітру, m/s\",Дощ"));
    const QByteArray time = QDateTime::fromMSecsSinceEpoch(1'800'000'000'600)
                                .toString(QStringLiteral("yyyy-MM-ddTHH:mm:ss.zzz"))
                                .toLatin1();
    QCOMPARE(lines[6].trimmed(), time + ",0.600000,6,20.50,40,1000.0,3.25,1");
    QVERIFY(!QFile::exists(target + QStringLiteral(".part")));
}

void TestRecording::exportsWorkbook() {
    const qint64 id = makeSession(12);
    // CI opens this file with another program and compares the cells: tests/check_workbook.py.
    const QString keep = qEnvironmentVariable("DS_KEEP_WORKBOOK");
    const QString target = keep.isEmpty() ? path("дані.xlsx") : keep;
    {
        QFile old(target);
        QVERIFY(old.open(QIODevice::WriteOnly)); // an old file is replaced
    }
    // On Linux Qt takes the locale of the user, and in many of them 1.5 is written as "1,5". Such
    // numbers would make the file unreadable.
    for (const char* const name : {"uk-UA", "uk_UA.UTF-8", "de_DE.UTF-8"}) {
        if (std::setlocale(LC_NUMERIC, name) != nullptr) {
            break;
        }
    }
    qInfo("decimal separator: %s", std::localeconv()->decimal_point);
    const ExportResult result = exportSession(m_file, id, target, false, noStop);
    std::setlocale(LC_NUMERIC, "C");
    QVERIFY2(result.ok, qPrintable(result.error));
    QCOMPARE(result.rows, 11);
    QFile file(target);
    QVERIFY(file.open(QIODevice::ReadOnly));
    const QByteArray bytes = file.readAll();
    QVERIFY(bytes.startsWith("PK\x03\x04"));
    for (const char* const name : {"xl/workbook.xml", "xl/worksheets/sheet3.xml"}) {
        QVERIFY2(bytes.contains(name), name);
    }
}

void TestRecording::exportCanBeCancelled() {
    const qint64 id = makeSession(1200);
    for (const char* const name : {"a.csv", "a.xlsx"}) {
        const ExportResult result =
            exportSession(m_file, id, path(name), false, [](double) { return false; });
        QVERIFY(!result.ok);
        QVERIFY(result.cancelled);
        QVERIFY(!QFile::exists(path(name)));
        QVERIFY(!QFile::exists(path(name) + QStringLiteral(".part")));
    }
}

void TestRecording::exportReportsBadTarget() {
    const qint64 id = makeSession(3);
    for (const char* const name : {"no-folder/a.csv", "no-folder/a.xlsx"}) {
        const ExportResult result = exportSession(m_file, id, path(name), false, noStop);
        QVERIFY(!result.ok);
        QVERIFY(!result.error.isEmpty());
    }
    QCOMPARE(exportSession(m_file, 99, path("a.csv"), false, noStop).error,
             QStringLiteral("The recorded session was not found"));
}

int main(int argc, char** argv) {
    const QCoreApplication app(argc, argv);
    const QStringList arguments = QCoreApplication::arguments();
    if (arguments.size() == 3 && arguments[1] == QLatin1String("--record")) {
        return recordForever(arguments[2]);
    }
    TestRecording test;
    return QTest::qExec(&test, argc, argv);
}
#include "tst_recording.moc"
