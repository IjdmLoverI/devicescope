#include "gui/main_window.h"

#include <QApplication>
#include <QCommandLineParser>
#include <QIcon>
#include <QStandardPaths>

#include <cstdlib>

namespace {

/// Saves a picture of the window and leaves; used by CI and for the README.
void takePictureLater(ds::MainWindow& window, const QString& file, int delayMs) {
    QTimer::singleShot(delayMs, &window, [&window, file] {
        const bool saved = window.grab().save(file);
        window.close();
        QCoreApplication::exit(saved ? EXIT_SUCCESS : EXIT_FAILURE);
    });
}

} // namespace

int main(int argc, char** argv) {
    const QApplication app(argc, argv);
    QCoreApplication::setApplicationName(QStringLiteral("DeviceScope"));
    QCoreApplication::setApplicationVersion(QStringLiteral(DS_VERSION));

    QGuiApplication::setWindowIcon(QIcon(QStringLiteral(":/icons/devicescope.png")));

    QCommandLineParser parser;
    parser.setApplicationDescription(QStringLiteral("Shows, records and exports data of a device"));
    parser.addHelpOption();
    parser.addVersionOption();
    const QCommandLineOption demo(QStringLiteral("demo"),
                                  QStringLiteral("Start the built-in simulator at once."));
    const QCommandLineOption dataDir(
        QStringLiteral("data-dir"), QStringLiteral("Keep settings and recordings in this folder."),
        QStringLiteral("folder"),
        QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation));
    const QCommandLineOption language(QStringLiteral("language"),
                                      QStringLiteral("Language of the window: en or uk."),
                                      QStringLiteral("code"));
    const QCommandLineOption theme(QStringLiteral("theme"), QStringLiteral("light or dark."),
                                   QStringLiteral("name"));
    const QCommandLineOption size(QStringLiteral("size"), QStringLiteral("Size of the window."),
                                  QStringLiteral("WxH"));
    const QCommandLineOption page(QStringLiteral("page"),
                                  QStringLiteral("Lower page: log, events, send, sessions or web."),
                                  QStringLiteral("name"));
    const QCommandLineOption web(
        QStringLiteral("web"),
        QStringLiteral("Turn on the web view on this port, only for this computer."),
        QStringLiteral("port"));
    const QCommandLineOption screenshot(
        QStringLiteral("screenshot"),
        QStringLiteral("Save a picture of the window after some seconds and quit."),
        QStringLiteral("file"));
    const QCommandLineOption after(QStringLiteral("after"),
                                   QStringLiteral("Seconds before the picture."),
                                   QStringLiteral("seconds"), QStringLiteral("5"));
    parser.addOptions({demo, dataDir, language, theme, size, page, web, screenshot, after});
    parser.process(app);

    int code = 0;
    {
        ds::MainWindow window(parser.value(dataDir));
        if (parser.isSet(language)) {
            window.setLanguage(parser.value(language));
        }
        if (parser.isSet(theme)) {
            window.setTheme(parser.value(theme) == QLatin1String("dark") ? ds::ThemeChoice::Dark
                                                                         : ds::ThemeChoice::Light);
        }
        if (parser.isSet(size)) {
            const QStringList parts = parser.value(size).split(QLatin1Char('x'));
            window.resize(parts.value(0).toInt(), parts.value(1).toInt());
        }
        if (parser.isSet(page)) {
            window.showPage(parser.value(page));
        }
        window.show();
        if (parser.isSet(demo)) {
            window.startDemo();
        }
        if (parser.isSet(web)) {
            window.startWebView(parser.value(web).toInt());
        }
        if (parser.isSet(screenshot)) {
            takePictureLater(window, parser.value(screenshot),
                             static_cast<int>(parser.value(after).toDouble() * 1000));
        }
        code = QApplication::exec();
    }
    if (!ds::Engine::joinStuckThreads(std::chrono::milliseconds(0))) {
        // A driver never returned. Everything is saved already, so leave without waiting for it.
        std::_Exit(code);
    }
    return code;
}
