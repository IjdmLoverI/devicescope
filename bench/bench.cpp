// How fast a device may be, and what it costs. See docs/measurement.md.
//
// The program starts itself a second time as the "device": a TCP server that sends packets with
// packet numbers at a given rate. The first process receives them with the real window: values,
// graph and log are drawn, and with --record everything is written to the disk too.
#include "gui/graph_widget.h"
#include "gui/main_window.h"

#include <QApplication>
#include <QCommandLineParser>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QProcess>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>

#include <cstdio>
#include <thread>

#ifdef Q_OS_WIN
#define NOMINMAX
#include <windows.h>
// After windows.h.
#include <psapi.h>
#else
#include <sys/resource.h>
#include <unistd.h>
#endif

namespace {

using namespace std::chrono_literals;
using Clock = std::chrono::steady_clock;

/// Processor time of this process in seconds, all threads together.
double processorSeconds() {
#ifdef Q_OS_WIN
    FILETIME created{};
    FILETIME ended{};
    FILETIME kernel{};
    FILETIME user{};
    GetProcessTimes(GetCurrentProcess(), &created, &ended, &kernel, &user);
    const auto seconds = [](const FILETIME& time) {
        ULARGE_INTEGER value{};
        value.LowPart = time.dwLowDateTime;
        value.HighPart = time.dwHighDateTime;
        return static_cast<double>(value.QuadPart) / 1e7;
    };
    return seconds(kernel) + seconds(user);
#else
    rusage usage{};
    getrusage(RUSAGE_SELF, &usage);
    const auto seconds = [](const timeval& time) {
        return static_cast<double>(time.tv_sec) + static_cast<double>(time.tv_usec) / 1e6;
    };
    return seconds(usage.ru_utime) + seconds(usage.ru_stime);
#endif
}

/// Memory of this process that is really in use, in megabytes.
double memoryMegabytes() {
#ifdef Q_OS_WIN
    PROCESS_MEMORY_COUNTERS counters{};
    GetProcessMemoryInfo(GetCurrentProcess(), &counters, sizeof(counters));
    return static_cast<double>(counters.WorkingSetSize) / 1e6;
#else
    long total = 0;
    long resident = 0;
    if (std::FILE* const file = std::fopen("/proc/self/statm", "r")) {
        if (std::fscanf(file, "%ld %ld", &total, &resident) != 2) {
            resident = 0;
        }
        std::fclose(file);
    }
    return static_cast<double>(resident) * static_cast<double>(sysconf(_SC_PAGESIZE)) / 1e6;
#endif
}

/// The other process: sends `rate` packets a second for `seconds` and prints how many there were.
int runDevice(int rate, int seconds) {
    const ds::PacketFormat& format = ds::builtInFormats().front().format;
    QTcpServer server;
    if (!server.listen(QHostAddress::LocalHost)) {
        return EXIT_FAILURE;
    }
    std::printf("%d\n", server.serverPort());
    std::fflush(stdout);
    if (!server.waitForNewConnection(20'000)) {
        return EXIT_FAILURE;
    }
    QTcpSocket* const peer = server.nextPendingConnection();
    const auto start = Clock::now();
    qint64 sent = 0;
    const qint64 all = qint64{rate} * seconds;
    while (sent < all) {
        const double elapsed = std::chrono::duration<double>(Clock::now() - start).count();
        const qint64 due = std::min(all, static_cast<qint64>(elapsed * rate));
        QByteArray data;
        for (; sent < due; ++sent) {
            const auto number = static_cast<double>(sent % 65536);
            const double wave = std::sin(static_cast<double>(sent) / rate);
            const ds::Bytes packet = ds::encodePacket(
                format, std::vector<double>{number, 25 + 10 * wave, 50 + 20 * wave,
                                            1010 + 20 * wave, 10 + 5 * wave, wave > 0 ? 1.0 : 0.0});
            data.append(reinterpret_cast<const char*>(packet.data()),
                        static_cast<qsizetype>(packet.size()));
        }
        peer->write(data);
        while (peer->bytesToWrite() > 0) {
            if (!peer->waitForBytesWritten(10'000)) {
                return EXIT_FAILURE; // the receiver does not take the data
            }
        }
        std::this_thread::sleep_for(2ms);
    }
    std::printf("%lld %.3f\n", static_cast<long long>(sent),
                std::chrono::duration<double>(Clock::now() - start).count());
    std::fflush(stdout);
    peer->waitForDisconnected(60'000);
    return EXIT_SUCCESS;
}

struct Result {
    bool ok = false;
    qint64 sent = 0;
    ds::Counters counters;
    double sendingSeconds = 0;
    /// Time between the last sent and the last received packet.
    double lag = 0;
    double processor = 0;
    double memoryEarly = 0;
    double memoryLate = 0;
};

void waitFor(std::chrono::milliseconds time) {
    QEventLoop loop;
    QTimer::singleShot(time, &loop, &QEventLoop::quit);
    loop.exec();
}

Result measure(int rate, int seconds, bool record) {
    Result result;
    QProcess device;
    device.start(QCoreApplication::applicationFilePath(),
                 {QStringLiteral("--device"), QString::number(rate), QString::number(seconds)});
    if (!device.waitForReadyRead(20'000)) {
        return result;
    }
    const auto port = static_cast<quint16>(device.readLine().trimmed().toUInt());

    const QTemporaryDir folder;
    ds::MainWindow window(folder.path());
    window.resize(1280, 800);
    window.show();
    ds::ConnectionChoice choice;
    choice.format = ds::builtInFormats().front().format;
    choice.source = ds::TcpSettings{QStringLiteral("127.0.0.1"), port};
    const double processorBefore = processorSeconds();
    const auto start = Clock::now();
    window.start(choice);
    window.setRecording(record);

    waitFor(std::chrono::seconds(std::min(seconds / 2, 60)));
    result.memoryEarly = memoryMegabytes();
    while (!device.canReadLine()) {
        if (device.state() != QProcess::Running) {
            return result;
        }
        waitFor(5ms);
    }
    const auto finished = Clock::now();
    const QList<QByteArray> answer = device.readLine().trimmed().split(' ');
    result.sent = answer.value(0).toLongLong();
    result.sendingSeconds = answer.value(1).toDouble();
    const auto received = [&window] {
        return static_cast<qint64>(window.engine().store()->status().counters.good);
    };
    while (received() < result.sent && Clock::now() - finished < 30s) {
        waitFor(2ms);
    }
    result.lag = std::chrono::duration<double>(Clock::now() - finished).count();
    const double elapsed = std::chrono::duration<double>(Clock::now() - start).count();
    result.processor = (processorSeconds() - processorBefore) / elapsed * 100;
    result.memoryLate = memoryMegabytes();
    result.counters = window.engine().store()->status().counters;
    result.ok = true;
    window.stop();
    device.kill();
    device.waitForFinished();
    return result;
}

} // namespace

int main(int argc, char** argv) {
    const QApplication app(argc, argv);
    const QStringList arguments = QCoreApplication::arguments();
    if (arguments.value(1) == QLatin1String("--device")) {
        return runDevice(arguments.value(2).toInt(), arguments.value(3).toInt());
    }
    QCommandLineParser parser;
    parser.addHelpOption();
    const QCommandLineOption rates(QStringLiteral("rates"),
                                   QStringLiteral("Packets a second, separated by commas."),
                                   QStringLiteral("list"), QStringLiteral("1000,10000,50000"));
    const QCommandLineOption seconds(QStringLiteral("seconds"),
                                     QStringLiteral("Length of one measurement."),
                                     QStringLiteral("n"), QStringLiteral("20"));
    const QCommandLineOption record(QStringLiteral("record"),
                                    QStringLiteral("Also write everything to the disk."));
    parser.addOptions({rates, seconds, record});
    parser.process(app);

    std::printf("| Packets/s | Sent | Received | Lost | Broken | Behind, s | Processor, %% of one "
                "core | Memory, MB (early / late) |\n|---|---|---|---|---|---|---|---|\n");
    bool complete = true;
    for (const QString& rate : parser.value(rates).split(QLatin1Char(','))) {
        const Result result =
            measure(rate.toInt(), parser.value(seconds).toInt(), parser.isSet(record));
        if (!result.ok) {
            std::printf("| %s | the device process failed |\n", qPrintable(rate));
            complete = false;
            continue;
        }
        std::printf("| %.0f | %lld | %llu | %llu | %llu | %.2f | %.0f | %.0f / %.0f |\n",
                    static_cast<double>(result.sent) / result.sendingSeconds,
                    static_cast<long long>(result.sent),
                    static_cast<unsigned long long>(result.counters.good),
                    static_cast<unsigned long long>(result.counters.lost),
                    static_cast<unsigned long long>(result.counters.broken), result.lag,
                    result.processor, result.memoryEarly, result.memoryLate);
        std::fflush(stdout);
        complete = complete && std::cmp_equal(result.counters.good, result.sent);
    }
    return complete ? EXIT_SUCCESS : EXIT_FAILURE;
}
