// Recording, a crash in the middle of it, replay and export.
#include "engine/engine.h"
#include "engine/exporter.h"

#include <QProcess>
#include <QtTest>

#include <clocale>
#include <cstdio>
#include <semaphore>

#ifdef Q_OS_LINUX
#include <csignal>
#include <sys/resource.h>
#endif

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

/// All records of a session. Nothing when the file could not be read to the end.
std::optional<std::vector<Record>> allRecords(Database& database, qint64 session) {
    std::vector<Record> all;
    std::vector<Record> page;
    do {
        if (!database.records(session, all.empty() ? 0 : all.back().id, 400, page)) {
            return std::nullopt;
        }
        all.insert(all.end(), page.begin(), page.end());
    } while (!page.empty());
    return all;
}

/// Overwrites some pages of the file, as a bad disk does.
bool damage(const QString& path, qint64 firstPage, qint64 pages) {
    QFile file(path);
    constexpr qint64 kPage = 4096;
    return file.open(QIODevice::ReadWrite) && file.size() > firstPage * kPage &&
           file.seek(firstPage * kPage) &&
           file.write(QByteArray(pages * kPage, '\xA5')) == pages * kPage;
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
    return sessions && !sessions->empty() && sessions->front().bytes > 0;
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
    void memoryLimitCoversWhatIsBeingWritten();
    void rejectsFileOfNewerVersion();

    void replayGivesTheSameValues_data();
    void replayGivesTheSameValues();
    void replayKeepsTheSpeed();
    void replayReportsMissingSession();

    void exportsCsv();
    void exportsWorkbook();
    void exportCanBeCancelled();
    void cancelledExportLeavesNoOpenFile();
    void exportReportsBadTarget();
    void exportKeepsWholeValues_data();
    void exportKeepsWholeValues();
    void headingsAreNotFormulas();
    void longEventTextDoesNotSpoilTheWorkbook();
    void fullTemporaryFolder();
    void damagedFileIsNotAShortSession();
    void damagedListIsAnError();
    void waitsForTheLastPortion();
    void realFullDisk();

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
    const std::vector<Record> all = allRecords(database, id).value_or(std::vector<Record>{});
    QCOMPARE(all.size(), 1501U);
    QCOMPARE(all[700].bytes, numbered(700));
    QVERIFY(all[700].at == 70s);
    QVERIFY(all.back().kind == RecordKind::Sent);
    QCOMPARE(database.events(id)->size(), 1U);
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
    const auto sessions = database.sessions().value_or(std::vector<SessionInfo>{});
    QCOMPARE(sessions.size(), 1U);
    QVERIFY(!sessions[0].closed);
    const auto records = allRecords(database, sessions[0].id);
    QVERIFY(records.has_value());
    qint64 bytes = 0;
    int number = 0;
    for (const Record& record : *records) {
        QCOMPARE(record.bytes, numbered(number++ % 65536)); // no holes inside
        bytes += record.bytes.size();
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
    QCOMPARE(database.sessions()->size(), 1U);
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
    const auto events = database.events(status.session).value_or(std::vector<StoredEvent>{});
    QVERIFY(!events.empty());
    qint64 reported = 0;
    for (const StoredEvent& event : events) {
        QVERIFY(event.text.endsWith(QLatin1String("not recorded: the disk is too slow")));
        reported += event.text.section(QLatin1Char(' '), 0, 0).toLongLong();
    }
    QCOMPARE(reported, status.dropped);
}

void TestRecording::memoryLimitCoversWhatIsBeingWritten() {
    constexpr qint64 kLimit = 100'000;
    const QByteArray piece(1000, 'x');
    Recorder recorder(m_file, infoFor(weather()), Micros(0), kLimit);
    QTRY_VERIFY(recorder.status().state == RecorderStatus::State::Recording);
    Database other(m_file);
    QVERIFY(other.open());
    QVERIFY(other.run(QStringLiteral("BEGIN IMMEDIATE"))); // the disk does not answer
    int given = 0;
    for (int round = 0; round < 4; ++round) {
        for (int i = 0; i < 200; ++i, ++given) {
            recorder.add(Micros(given), RecordKind::Received, piece);
        }
        QTest::qWait(300); // the recorder takes the queue and gets stuck with it
    }
    const qint64 held = qint64{given} * piece.size() - recorder.status().dropped;
    QVERIFY2(held <= kLimit, qPrintable(QString::number(held)));
    other.rollback();
    recorder.waitUntilSaved();
    QCOMPARE(recorder.status().bytes, held);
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

namespace {

/// Gives prepared pieces, then stays silent. With `reconnects` the connection breaks in the middle.
class PreparedSource final : public Source {
public:
    PreparedSource(std::vector<Bytes> pieces, bool breaksAtTheEnd)
        : m_pieces(std::move(pieces)), m_breaks(breaksAtTheEnd) {
        connect(&m_timer, &QTimer::timeout, this, [this] {
            if (m_next < m_pieces.size()) {
                const Bytes& piece = m_pieces[m_next++];
                emit received(QByteArray(reinterpret_cast<const char*>(piece.data()),
                                         static_cast<qsizetype>(piece.size())));
            } else if (m_breaks) {
                fail(Message("the connection broke"));
            }
        });
    }
    void open() override {
        emit opened();
        m_timer.start(1);
    }
    void close() override { m_timer.stop(); }

private:
    bool writeBytes(const QByteArray& /*bytes*/) override { return false; }
    std::vector<Bytes> m_pieces;
    std::size_t m_next = 0;
    bool m_breaks;
    QTimer m_timer{this};
};

} // namespace

void TestRecording::replayGivesTheSameValues_data() {
    QTest::addColumn<bool>("reconnects");
    QTest::newRow("one connection") << false;
    QTest::newRow("with a reconnect") << true;
}

/// Everything that the live view showed comes out of the file again: entries, values, counters, and
/// the times up to the start of the recording.
void TestRecording::replayGivesTheSameValues() {
    QFETCH(bool, reconnects);
    DeviceSimulator device(
        weather(),
        {.packetsPerSecond = 1000,
         .seed = 5,
         .faults = {.noise = 0.05, .cut = 0.05, .badChecksum = 0.05, .shuffledReads = true}});
    std::vector<Bytes> pieces = device.advance(1s);
    const auto half = pieces.begin() + static_cast<std::ptrdiff_t>(pieces.size() / 2);
    const std::vector<Bytes> second(half, pieces.end());
    pieces.erase(half, pieces.end());

    LinkPolicy policy;
    policy.firstPause = 50ms;
    policy.silenceLimit = 0ms;
    std::atomic<bool> go = false;
    Engine engine;
    engine.start(
        [&, attempt = 0]() mutable -> std::unique_ptr<Source> {
            // The first byte must be in the recording, so the device waits for the recorder.
            while (!go) {
                std::this_thread::sleep_for(1ms);
            }
            if (attempt++ == 0) {
                std::vector<Bytes> all = pieces;
                if (!reconnects) {
                    all.insert(all.end(), second.begin(), second.end());
                }
                return std::make_unique<PreparedSource>(all, reconnects);
            }
            return std::make_unique<PreparedSource>(second, false);
        },
        weather(), policy, QStringLiteral("prepared"), 0);
    engine.startRecording(m_file);
    go = true;
    std::uint64_t bytes = 0;
    for (const std::vector<Bytes>& part : {pieces, second}) {
        for (const Bytes& piece : part) {
            bytes += piece.size();
        }
    }
    QTRY_COMPARE_WITH_TIMEOUT(engine.store()->status().counters.bytesIn, bytes, 20'000);
    QTest::qWait(400); // the quiet line ends the last packet
    engine.stopRecording();
    QTRY_VERIFY(engine.recording()->state == RecorderStatus::State::Finished);
    const qint64 id = engine.recording()->session;
    engine.stop();
    const auto live = engine.store();

    engine.start(ReplaySettings{.database = m_file, .session = id, .speed = 0}, weather(), {});
    QTRY_COMPARE(engine.store()->status().state, LinkState::Ended);
    const auto replay = engine.store();
    const Counters before = live->status().counters;
    const Counters after = replay->status().counters;
    QVERIFY(before.good > 700 && before.broken > 40 && before.lost > 40);
    QCOMPARE(after.good, before.good);
    QCOMPARE(after.broken, before.broken);
    QCOMPARE(after.lost, before.lost);
    QCOMPARE(after.jumps, before.jumps);
    QCOMPARE(after.looseBytes, before.looseBytes);
    QCOMPARE(after.bytesIn, before.bytesIn);

    const auto liveLog = live->logAfter(0, SIZE_MAX);
    const auto replayLog = replay->logAfter(0, SIZE_MAX);
    QCOMPARE(replayLog.size(), liveLog.size());
    const Micros shift = liveLog.front().entry.at - replayLog.front().entry.at;
    for (std::size_t i = 0; i < liveLog.size(); ++i) {
        QVERIFY(replayLog[i].entry.kind == liveLog[i].entry.kind);
        QVERIFY(replayLog[i].entry.bytes == liveLog[i].entry.bytes);
        // The very last bytes wait for more. The live view gives up after a quiet moment, and the
        // replay at the end of the file, which is a little earlier.
        const Micros late = liveLog[i].entry.at - shift - replayLog[i].entry.at;
        QVERIFY2(
            late == 0us || (i + 3 >= liveLog.size() && late == Decoder::kQuiet),
            qPrintable(
                QStringLiteral("%1 of %2: %3 us").arg(i).arg(liveLog.size()).arg(late.count())));
    }
    for (std::size_t field = 0; field < weather().fields.size(); ++field) {
        const auto livePoints = live->history(field, 0s, 1h, SIZE_MAX);
        const auto replayPoints = replay->history(field, 0s, 1h, SIZE_MAX);
        QCOMPARE(replayPoints.size(), livePoints.size());
        for (std::size_t i = 0; i < livePoints.size(); ++i) {
            QCOMPARE(replayPoints[i].low, livePoints[i].low);
            QVERIFY(replayPoints[i].at + shift == livePoints[i].at);
        }
    }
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
    Engine engine;
    engine.start(ReplaySettings{.database = m_file, .session = 77}, weather(), {});
    QTRY_COMPARE(engine.store()->status().state, LinkState::Ended); // and no new attempts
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
                            "\"Тиск, гПа\",\"Швидкість вітру, м/с\",Дощ"));
    const QByteArray time = QDateTime::fromMSecsSinceEpoch(1'800'000'000'600)
                                .toString(QStringLiteral("yyyy-MM-ddTHH:mm:ss.zzz"))
                                .toLatin1();
    QCOMPARE(lines[6].trimmed(), time + ",0.600000,6,20.5,40,1000,3.25,1");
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

/// The workbook keeps its rows in temporary files. They have no name on Linux, so an open file is
/// the only trace of a forgotten one.
void TestRecording::cancelledExportLeavesNoOpenFile() {
#ifdef Q_OS_LINUX
    const auto openFiles = [] {
        return QDir(QStringLiteral("/proc/self/fd"))
            .entryList(QDir::System | QDir::AllEntries)
            .size();
    };
    const qint64 id = makeSession(1200);
    const auto before = openFiles();
    for (int i = 0; i < 5; ++i) {
        QVERIFY(exportSession(m_file, id, path("a.xlsx"), false, [](double) {
                    return false;
                }).cancelled);
    }
    QCOMPARE(openFiles(), before);
#else
    QSKIP("Counts the open files in /proc");
#endif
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

namespace {

/// Records one packet of an own format and returns the lines of the exported table.
QList<QByteArray> exportedTable(const QString& database, const QString& target,
                                const std::string& json, const std::vector<double>& values) {
    const FormatResult result = parsePacketFormat(json);
    if (const auto* const error = std::get_if<FormatError>(&result)) {
        qFatal("%s", error->english().c_str());
    }
    const auto& format = std::get<PacketFormat>(result);
    const Bytes packet = encodePacket(format, values);
    qint64 id = 0;
    {
        Recorder recorder(database, infoFor(format), Micros(0));
        recorder.add(Micros(0), RecordKind::Received,
                     QByteArray(reinterpret_cast<const char*>(packet.data()),
                                static_cast<qsizetype>(packet.size())));
        recorder.waitUntilSaved();
        id = recorder.status().session;
    }
    const ExportResult exported = exportSession(database, id, target, false, noStop);
    QFile file(target);
    if (!exported.ok || !file.open(QIODevice::ReadOnly)) {
        return {};
    }
    return file.readAll().mid(3).split('\n');
}

} // namespace

void TestRecording::exportKeepsWholeValues_data() {
    QTest::addColumn<QByteArray>("field");
    QTest::addColumn<double>("value");
    QTest::addColumn<QByteArray>("written");
    const auto add = [](const char* field, double value, const char* written) {
        QTest::newRow(field) << QByteArray(field) << value << QByteArray(written);
    };
    add(R"("type": "i16", "scale": 0.25)", 20.25, "20.25");
    add(R"("type": "i16", "scale": 1.5)", 1.5, "1.5");
    add(R"("type": "i16", "scale": 0.01)", 29.76, "29.76"); // and not 29.760000000000002
    add(R"("type": "i16", "scale": 0.25, "decimals": 0)", 0.75, "0.75");
    add(R"("type": "f32")", 0.00004, "4e-05");
    add(R"("type": "f32", "decimals": 1)", 0.1, "0.1");
    add(R"("type": "f64")", 1.0 / 3, "0.3333333333333333");
    add(R"("type": "u64")", 9007199254740992.0, "9007199254740992");
    add(R"("type": "i32")", -2147483648.0, "-2147483648");
}

void TestRecording::exportKeepsWholeValues() {
    QFETCH(QByteArray, field);
    QFETCH(double, value);
    QFETCH(QByteArray, written);
    const auto lines = exportedTable(m_file, path("a.csv"),
                                     R"({ "name": "x", "start": "01", "byteOrder": "big",
                                         "fields": [ { "name": "v", )" +
                                         field.toStdString() + " } ] }",
                                     {value});
    QCOMPARE(lines.size(), 3);
    QCOMPARE(lines[1].trimmed().split(',').back(), written);
}

void TestRecording::headingsAreNotFormulas() {
    const auto lines =
        exportedTable(m_file, path("a.csv"),
                      R"json({ "name": "x", "start": "01", "byteOrder": "big", "fields": [
            { "name": "a", "type": "u8", "label": "=HYPERLINK(\"http://x\")" },
            { "name": "b", "type": "u8", "label": "+1", "unit": "V" },
            { "name": "c", "type": "u8", "label": "-1" },
            { "name": "d", "type": "u8", "label": "@x" },
            { "name": "e", "type": "u8", "label": "a\rb" },
            { "name": "f", "type": "u8", "label": "\t=1" },
            { "name": "g", "type": "u8", "label": "2-1" } ]
})json",
                      std::vector<double>(7, 1));
    QCOMPARE(lines.size(), 3);
    QCOMPARE(lines[0].trimmed(),
             QByteArray("time,seconds,\"'=HYPERLINK(\"\"http://x\"\")\",\"'+1, V\",'-1,'@x,"
                        "\"a\rb\",'\t=1,2-1"));
}

void TestRecording::longEventTextDoesNotSpoilTheWorkbook() {
    qint64 id = 0;
    {
        Recorder recorder(m_file, infoFor(weather()), Micros(0));
        recorder.add(Micros(0), RecordKind::Received, numbered(0));
        recorder.addEvent({1s, 1'800'000'001'000, EventKind::Command,
                           Message("%1", {std::string(40'000, 'a')})}); // a cell holds 32,767
        recorder.waitUntilSaved();
        id = recorder.status().session;
    }
    const ExportResult result = exportSession(m_file, id, path("a.xlsx"), false, noStop);
    QVERIFY2(result.ok, qPrintable(result.error));
}

/// The rows of a workbook go through the temporary folder. When it is full, the library makes a
/// damaged file and reports success.
void TestRecording::fullTemporaryFolder() {
#ifdef Q_OS_LINUX
    const qint64 id = makeSession(30'000);
    std::signal(SIGXFSZ, SIG_IGN);
    rlimit before{};
    QCOMPARE(getrlimit(RLIMIT_FSIZE, &before), 0);
    rlimit small = before;
    small.rlim_cur = 2'000'000; // the packed workbook would fit, its temporary files do not
    QCOMPARE(setrlimit(RLIMIT_FSIZE, &small), 0);
    const ExportResult result = exportSession(m_file, id, path("a.xlsx"), false, noStop);
    QCOMPARE(setrlimit(RLIMIT_FSIZE, &before), 0);
    QVERIFY(!result.ok);
    QVERIFY(!result.partial);
    QVERIFY2(result.error.contains(QLatin1String("temporary folder")), qPrintable(result.error));
    QVERIFY(!QFile::exists(path("a.xlsx")));
    // The same export with enough room.
    const ExportResult again = exportSession(m_file, id, path("a.xlsx"), false, noStop);
    QVERIFY2(again.ok, qPrintable(again.error));
    QVERIFY(QFileInfo(path("a.xlsx")).size() < 2'000'000);
#else
    QSKIP("Limits the size of files, which only Linux can do for one process");
#endif
}

void TestRecording::damagedFileIsNotAShortSession() {
    const int packets = 20'000;
    const qint64 id = makeSession(packets);
    QVERIFY(damage(m_file, QFileInfo(m_file).size() / 4096 / 2, 3));

    for (const char* const name : {"a.csv", "a.xlsx"}) {
        const ExportResult result = exportSession(m_file, id, path(name), false, noStop);
        QVERIFY(!result.ok);
        QVERIFY(result.partial);
        QVERIFY(!result.error.isEmpty());
        QVERIFY2(result.rows > 1000 && result.rows < packets - 1000,
                 qPrintable(QString::number(result.rows)));
        QVERIFY(!QFile::exists(path(name))); // nobody takes it for the whole session
        QVERIFY(result.file.contains(QLatin1String(" (partial).")));
        QVERIFY(QFileInfo(result.file).size() > 10'000);
        // A second try does not replace the first one: nobody was asked.
        const ExportResult second = exportSession(m_file, id, path(name), false, noStop);
        QVERIFY(second.file.contains(QLatin1String(" (partial 2).")));
        QVERIFY(QFile::exists(result.file));
    }
    Engine engine;
    engine.start(ReplaySettings{.database = m_file, .session = id, .speed = 0}, weather(), {});
    QTRY_COMPARE(engine.store()->status().state, LinkState::Ended);
    const LiveStatus status = engine.store()->status();
    QVERIFY(status.counters.good > 1000);
    QVERIFY(status.detail.english().starts_with("The recording is damaged"));
    const auto events = engine.store()->eventsAfter(0);
    QVERIFY(events.back().event.message.english().starts_with("The recording is damaged"));
}

void TestRecording::damagedListIsAnError() {
    makeSession(10);
    QVERIFY(damage(m_file, 1, QFileInfo(m_file).size() / 4096 - 1)); // only the header is whole
    Database database(m_file);
    QVERIFY(database.open());
    QVERIFY(!database.sessions().has_value());
    QVERIFY(!database.error().isEmpty());
}

namespace {

/// Gives some packets and then hangs inside of a write, like a broken driver.
class HangingSource final : public Source {
public:
    explicit HangingSource(std::shared_ptr<std::binary_semaphore> release)
        : m_release(std::move(release)) {}
    void open() override {
        emit opened();
        QMetaObject::invokeMethod(
            this,
            [this] {
                for (int i = 0; i < 100; ++i) {
                    emit received(numbered(i));
                }
            },
            Qt::QueuedConnection);
    }
    void close() override {}

private:
    bool writeBytes(const QByteArray& /*bytes*/) override {
        m_release->acquire();
        return false;
    }
    std::shared_ptr<std::binary_semaphore> m_release;
};

} // namespace

/// The disk is slow and a driver hangs, both at the moment when the user closes the program.
void TestRecording::waitsForTheLastPortion() {
    const auto release = std::make_shared<std::binary_semaphore>(0);
    qint64 id = 0;
    std::thread slowDisk;
    {
        Engine engine;
        engine.start([release] { return std::make_unique<HangingSource>(release); }, weather(), {},
                     QStringLiteral("hanging"), 0);
        engine.startRecording(m_file);
        QTRY_COMPARE_WITH_TIMEOUT(engine.recording()->bytes, 100 * numbered(0).size(), 20'000);
        id = engine.recording()->session;
        std::binary_semaphore locked(0);
        slowDisk = std::thread([&locked, file = m_file] {
            Database other(file);
            const bool holds = other.open() && other.run(QStringLiteral("BEGIN IMMEDIATE"));
            locked.release();
            if (holds) {
                std::this_thread::sleep_for(3s); // longer than the patience with the driver
                other.rollback();
            }
        });
        locked.acquire();
        engine.send({.line = "X"}); // the thread of the session does not come back from this
        QTest::qWait(100);
    }
    // The program would leave now.
    Database database(m_file);
    QVERIFY(database.open());
    QVERIFY(database.session(id)->closed);
    QCOMPARE(Engine::stuckThreads(), 1);
    slowDisk.join();
    release->release();
    QVERIFY(Engine::joinStuckThreads(10s));
}

/// CI gives a disk of one megabyte. The trigger in diskFullStopsOnlyTheRecording() only plays a
/// full disk; this one is real.
void TestRecording::realFullDisk() {
    const QString disk = qEnvironmentVariable("DS_SMALL_DISK");
    if (disk.isEmpty()) {
        QSKIP("Set DS_SMALL_DISK to a folder on a very small disk");
    }
    const QString file = disk + QStringLiteral("/sessions.sqlite");
    const QString other = disk + QStringLiteral("/other.bin");
    {
        QFile filler(other);
        QVERIFY(filler.open(QIODevice::WriteOnly));
        QCOMPARE(filler.write(QByteArray(300'000, 'x')), 300'000);
    }
    qint64 id = 0;
    qint64 saved = 0;
    {
        Recorder recorder(file, infoFor(weather()), Micros(0));
        int number = 0;
        const auto addPackets = [&](int count) {
            for (int i = 0; i < count; ++i, ++number) {
                recorder.add(std::chrono::milliseconds(number), RecordKind::Received,
                             numbered(number % 65536));
            }
        };
        // One small portion must be saved before the flood, or a fast computer fills the disk with
        // the very first one.
        addPackets(100);
        QTRY_VERIFY(recorder.status().bytes > 0 || !recorder.active());
        while (recorder.active() && number < 1'000'000) {
            addPackets(100);
            std::this_thread::sleep_for(1ms);
        }
        const RecorderStatus status = recorder.status();
        QVERIFY(status.state == RecorderStatus::State::Failed);
        QVERIFY2(status.error.contains(QLatin1String("full")), qPrintable(status.error));
        id = status.session;
        saved = status.bytes;
    }
    QVERIFY(saved > 0);
    QVERIFY(QFile::remove(other)); // the user makes some room
    Database database(file);
    QVERIFY2(database.open(), qPrintable(database.error()));
    const auto records = allRecords(database, id);
    QVERIFY(records.has_value());
    QCOMPARE(static_cast<qint64>(records->size()) * numbered(0).size(), saved);
    QCOMPARE(records->back().bytes, numbered((static_cast<int>(records->size()) - 1) % 65536));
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
