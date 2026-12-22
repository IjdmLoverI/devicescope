// The window as a user works with it, on the "offscreen" platform.
#include "gui/graph_widget.h"
#include "gui/main_window.h"
#include "gui/send_page.h"
#include "gui/sessions_page.h"
#include "gui/text.h"
#include "gui/web_page_tab.h"

#include <QAbstractButton>
#include <QAbstractItemDelegate>
#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QLineEdit>
#include <QListWidget>
#include <QMenuBar>
#include <QPushButton>
#include <QScrollBar>
#include <QSpinBox>
#include <QStatusBar>
#include <QTabBar>
#include <QTableView>
#include <QTcpServer>
#include <QTcpSocket>
#include <QtTest>

#include <semaphore>

using namespace ds;
using namespace std::chrono_literals;

namespace {

/// Every label and button on the screen whose text does not fit into it.
QStringList cutTexts(const QWidget& window) {
    QStringList result;
    const auto say = [&result](const QWidget* widget, const QString& text) {
        result += QStringLiteral("%1 \"%2\" has %3x%4, wants %5x%6")
                      .arg(QString::fromLatin1(widget->metaObject()->className()), text)
                      .arg(widget->width())
                      .arg(widget->height())
                      .arg(widget->sizeHint().width())
                      .arg(widget->sizeHint().height());
    };
    for (const QWidget* const widget : window.findChildren<QWidget*>()) {
        if (!widget->isVisibleTo(&window)) {
            continue;
        }
        if (const auto* const label = qobject_cast<const QLabel*>(widget)) {
            if (qobject_cast<const ElidedLabel*>(widget) != nullptr || label->text().isEmpty()) {
                continue;
            }
            const bool fits = label->wordWrap()
                                  ? label->height() >= label->heightForWidth(label->width())
                                  : label->width() >= label->sizeHint().width();
            if (!fits) {
                say(label, label->text());
            }
        } else if (const auto* const button = qobject_cast<const QPushButton*>(widget)) {
            if (button->width() < button->sizeHint().width() ||
                button->height() < button->sizeHint().height()) {
                say(button, button->text());
            }
        } else if (const auto* const box = qobject_cast<const QComboBox*>(widget)) {
            const int needed = box->fontMetrics().horizontalAdvance(box->currentText()) + 24;
            if (box->width() < needed) {
                say(box, box->currentText());
            }
        } else if (const auto* const bar = qobject_cast<const QTabBar*>(widget)) {
            if (bar->width() < bar->sizeHint().width()) {
                say(bar, QStringLiteral("tabs"));
            }
        }
        // Nothing may lie outside of its parent.
        const QWidget* const parent = widget->parentWidget();
        const bool scrolled =
            qobject_cast<const QAbstractScrollArea*>(parent) != nullptr ||
            (parent != nullptr && parent->objectName() == QLatin1String("qt_scrollarea_viewport"));
        if (parent != nullptr && !widget->isWindow() && !scrolled &&
            (qobject_cast<const QLabel*>(widget) != nullptr ||
             qobject_cast<const QPushButton*>(widget) != nullptr) &&
            !parent->rect().contains(widget->geometry())) {
            say(widget, QStringLiteral("outside of its parent"));
        }
    }
    return result;
}

QPushButton* buttonWith(QWidget& window, const QString& text) {
    for (QPushButton* const button : window.findChildren<QPushButton*>()) {
        if (button->text() == text && button->isVisibleTo(&window)) {
            return button;
        }
    }
    return nullptr;
}

ConnectionChoice simulatorChoice(double rate) {
    ConnectionChoice choice;
    choice.format = builtInFormats().front().format;
    choice.source = SimulatorSettings{.device = {.packetsPerSecond = rate}};
    return choice;
}

} // namespace

class TestWindow : public QObject {
    Q_OBJECT

private slots:
    void init();
    void cleanup();

    void demoShowsDataEverywhere();
    void stopKeepsThePicture();
    void recordsAndPlaysBack();
    void exportsFromThePage();
    void pauseAndZoom();
    void choosesFields();
    void logStandsStillWhileScrolled();
    void stuckPortDoesNotFreezeTheWindow();
    void sendsSavedCommand();
    void remembersCommands();
    void showsWebView();
    void everythingIsTranslated();
    void dialogChecksInput();
    void dialogShowsMistakeInFormat();
    void dialogRemembersValues();
    void nothingIsCut_data();
    void nothingIsCut();
    void darkAndLightDiffer();
    void drawsLongAndEmptyHistory();

private:
    template <typename T> T* child(const char* name) {
        return m_window->findChild<T*>(QLatin1String(name));
    }
    void setLanguage(const char* code) {
        m_window->setLanguage(QString::fromLatin1(code));
        QCoreApplication::processEvents(); // Qt tells the widgets about it from the event loop
    }
    std::unique_ptr<QTemporaryDir> m_dir;
    std::unique_ptr<MainWindow> m_window;
};

void TestWindow::init() {
    m_dir = std::make_unique<QTemporaryDir>();
    m_window = std::make_unique<MainWindow>(m_dir->path());
    setLanguage("en");
    m_window->resize(1024, 640);
    m_window->show();
}

void TestWindow::cleanup() {
    m_window.reset();
    QCOMPARE(Engine::stuckThreads(), 0);
}

void TestWindow::demoShowsDataEverywhere() {
    QPushButton* const demo = buttonWith(*m_window, QStringLiteral("Start demo"));
    QVERIFY(demo != nullptr);
    demo->click();
    auto* const log = child<QTableView>("logView");
    auto* const values = child<QTableView>("valuesView");
    QTRY_VERIFY(log->model()->rowCount() > 10);
    QCOMPARE(values->model()->rowCount(), 6);
    const QString temperature =
        values->model()->index(1, ValuesModel::Value).data(Qt::DisplayRole).toString();
    QVERIFY2(temperature.contains(QLatin1Char('.')), qPrintable(temperature));
    QVERIFY(log->model()
                ->index(0, LogModel::Data)
                .data()
                .toString()
                .startsWith(QLatin1String("AA 55 0A")));
    QCOMPARE(child<QTableView>("events")->model()->index(0, 1).data().toString(),
             QStringLiteral("Connected"));
    // The graph draws something in the colour of the first field.
    auto* const graph = m_window->findChild<GraphWidget*>();
    const QRgb color = Theme::current().line(1).rgb();
    const auto hasColor = [&] {
        const QImage image = graph->grab().toImage();
        for (int y = 0; y < image.height(); ++y) {
            for (int x = 80; x < image.width(); ++x) {
                if (image.pixel(x, y) == color) {
                    return true;
                }
            }
        }
        return false;
    };
    QTRY_VERIFY(hasColor());
}

void TestWindow::stopKeepsThePicture() {
    m_window->start(simulatorChoice(100));
    QTRY_VERIFY(m_window->engine().store()->status().counters.good > 20);
    buttonWith(*m_window, QStringLiteral("Stop"))->click();
    QVERIFY(!m_window->engine().running());
    QVERIFY(child<QTableView>("logView")->model()->rowCount() > 0);
    QVERIFY(!buttonWith(*m_window, QStringLiteral("Record"))->isEnabled());
    m_window->start(simulatorChoice(100)); // and again
    QTRY_VERIFY(m_window->engine().store()->status().counters.good > 20);
}

void TestWindow::recordsAndPlaysBack() {
    m_window->start(simulatorChoice(200));
    buttonWith(*m_window, QStringLiteral("Record"))->click();
    QTRY_VERIFY(m_window->engine().recording()->bytes > 1000);
    buttonWith(*m_window, QStringLiteral("Stop recording"))->click();
    auto* const page = m_window->findChild<SessionsPage*>();
    auto* const table = page->findChild<QTableView*>();
    QTRY_COMPARE(table->model()->rowCount(), 1);
    QTRY_COMPARE(table->model()->index(0, SessionsModel::State).data().toString(),
                 QStringLiteral("complete"));
    m_window->showPage(QStringLiteral("sessions"));
    page->findChild<QComboBox*>()->setCurrentIndex(5); // as fast as possible
    buttonWith(*page, QStringLiteral("Play"))->click();
    QTRY_COMPARE(m_window->engine().store()->status().state, LinkState::Ended);
    QVERIFY(m_window->engine().store()->status().counters.good > 10);
    QVERIFY(!buttonWith(*m_window, QStringLiteral("Record"))->isEnabled()); // no copy of a copy
}

void TestWindow::exportsFromThePage() {
    m_window->start(simulatorChoice(500));
    m_window->setRecording(true);
    QTRY_VERIFY(m_window->engine().recording()->bytes > 1000);
    m_window->stop();
    auto* const page = m_window->findChild<SessionsPage*>();
    QTRY_COMPARE(page->findChild<QTableView*>()->model()->rowCount(), 1);
    const QString target = m_dir->filePath(QStringLiteral("out.csv"));
    page->exportTo(target);
    QVERIFY(page->exporting());
    QTRY_VERIFY(!page->exporting());
    QVERIFY(QFileInfo(target).size() > 100);
    page->exportTo(m_dir->filePath(QStringLiteral("no/such/folder.csv")));
    const auto failed = [page] {
        const auto labels = page->findChildren<QLabel*>();
        return std::ranges::any_of(labels, [](const QLabel* label) {
            return label->toolTip().startsWith(QLatin1String("The export failed: "));
        });
    };
    QTRY_VERIFY(failed());
}

void TestWindow::pauseAndZoom() {
    m_window->start(simulatorChoice(100));
    auto* const graph = m_window->findChild<GraphWidget*>();
    QTRY_VERIFY(m_window->engine().store()->status().counters.good > 50);
    graph->setSpan(1s);
    buttonWith(*m_window, QStringLiteral("Pause"))->click();
    QVERIFY(!graph->following());
    QTest::qWait(50);
    const QImage still = graph->grab().toImage();
    QTest::qWait(200);
    QCOMPARE(graph->grab().toImage(), still); // really still

    graph->zoom(0.5, 0.5);
    QVERIFY(graph->span() == 500ms);
    graph->zoom(1e-9, 0.5);
    QVERIFY(graph->span() == GraphWidget::kShortest);
    graph->zoom(1e9, 0.5);
    QVERIFY(graph->span() == GraphWidget::kLongest);
    QTest::keyClick(graph, Qt::Key_End);
    QVERIFY(graph->following());
    QTest::keyClick(graph, Qt::Key_Left);
    QVERIFY(!graph->following());
    graph->move(100); // far to the right: back to the live picture
    QVERIFY(graph->following());
}

void TestWindow::choosesFields() {
    m_window->start(simulatorChoice(20));
    auto* const graph = m_window->findChild<GraphWidget*>();
    auto* const model = child<QTableView>("valuesView")->model();
    QCOMPARE(graph->fields(), (std::set<std::size_t>{1, 2, 3, 4}));
    QVERIFY(model->setData(model->index(1, 0), Qt::Unchecked, Qt::CheckStateRole));
    QVERIFY(model->setData(model->index(5, 0), Qt::Checked, Qt::CheckStateRole));
    QCOMPARE(graph->fields(), (std::set<std::size_t>{2, 3, 4, 5}));
    for (int row = 0; row < model->rowCount(); ++row) {
        model->setData(model->index(row, 0), Qt::Unchecked, Qt::CheckStateRole);
    }
    QVERIFY(!graph->grab().isNull()); // the hint instead of an empty picture

    // Six graphs do not fit into a low window, and the window says so.
    for (int row = 0; row < model->rowCount(); ++row) {
        model->setData(model->index(row, 0), Qt::Checked, Qt::CheckStateRole);
    }
    m_window->resize(853, 480);
    const auto said = [this] {
        const auto labels = m_window->findChildren<QLabel*>();
        return std::ranges::any_of(labels, [](const QLabel* label) {
            return label->toolTip().contains(QLatin1String("make the window higher"));
        });
    };
    QTRY_VERIFY(said());
    m_window->resize(1200, 1100);
    QTRY_VERIFY(!said());
}

void TestWindow::logStandsStillWhileScrolled() {
    m_window->start(simulatorChoice(500));
    auto* const log = child<QTableView>("logView");
    QTRY_VERIFY(log->model()->rowCount() > 200);
    log->verticalScrollBar()->setValue(0);
    const int rows = log->model()->rowCount();
    QTest::qWait(400);
    QCOMPARE(log->model()->rowCount(), rows);
    QTRY_VERIFY(buttonWith(*m_window, QStringLiteral("Go to the latest")) != nullptr);
    buttonWith(*m_window, QStringLiteral("Go to the latest"))->click();
    QTRY_VERIFY(log->model()->rowCount() > rows);
}

namespace {

class StuckSource final : public Source {
public:
    explicit StuckSource(std::shared_ptr<std::binary_semaphore> release)
        : m_release(std::move(release)) {}
    void open() override { m_release->acquire(); }
    void close() override {}

private:
    bool writeBytes(const QByteArray& /*bytes*/) override { return false; }
    /// Shared: the thread of the driver may outlive the test function.
    std::shared_ptr<std::binary_semaphore> m_release;
};

} // namespace

void TestWindow::stuckPortDoesNotFreezeTheWindow() {
    const auto release = std::make_shared<std::binary_semaphore>(0);
    m_window->engine().start([release] { return std::make_unique<StuckSource>(release); },
                             builtInFormats().front().format, {}, QStringLiteral("stuck"), 0);
    QTest::qWait(50);
    QElapsedTimer timer;
    timer.start();
    m_window->stop();
    m_window->startDemo();
    QVERIFY2(timer.elapsed() < 500, qPrintable(QString::number(timer.elapsed())));
    QTRY_VERIFY(m_window->engine().store()->status().counters.good > 3);
    release->release();
}

void TestWindow::sendsSavedCommand() {
    m_window->start(simulatorChoice(50));
    m_window->showPage(QStringLiteral("send"));
    auto* const page = m_window->findChild<SendPage*>();
    auto* const list = page->findChild<QListWidget*>();
    QVERIFY(list->count() >= 3); // examples for the simulator
    list->setCurrentRow(0);
    QPushButton* const send = buttonWith(*page, QStringLiteral("Send"));
    QTRY_VERIFY(send->isEnabled());
    send->click();
    const auto* const model = page->findChild<QTableView*>()->model();
    QTRY_COMPARE(model->rowCount(), 1);
    QTRY_VERIFY(model->index(0, CommandsModel::Result)
                    .data()
                    .toString()
                    .startsWith(QLatin1String("@1 PONG (")));
    QCOMPARE(model->index(0, CommandsModel::Name).data().toString(), QStringLiteral("Ping"));

    // An own line. Nobody answers "HELLO" in the expected way.
    page->findChildren<QLineEdit*>().front()->setText(QStringLiteral("HELLO"));
    for (QLineEdit* const edit : page->findChildren<QLineEdit*>()) {
        if (edit->placeholderText().startsWith(QLatin1String("the answer begins"))) {
            edit->setText(QStringLiteral("NEVER"));
        }
    }
    send->click();
    QTRY_COMPARE(model->index(0, CommandsModel::Result).data().toString(),
                 QStringLiteral("No answer in time"));
    m_window->stop();
    QTRY_VERIFY(!send->isEnabled());
}

void TestWindow::remembersCommands() {
    QSettings settings(m_dir->filePath(QStringLiteral("commands.ini")), QSettings::IniFormat);
    int before = 0;
    {
        SendPage page(settings);
        auto* const list = page.findChild<QListWidget*>();
        before = list->count();
        list->setCurrentRow(1);
        buttonWith(page, QStringLiteral("Delete"))->click();
    }
    SendPage again(settings);
    auto* const list = again.findChild<QListWidget*>();
    QCOMPARE(list->count(), before - 1);
    // The text with "{id}" and the timeout survive the file.
    list->setCurrentRow(0);
    QCOMPARE(again.findChildren<QLineEdit*>().front()->text(), QStringLiteral("@{id} PING"));
    while (list->count() > 0) {
        list->setCurrentRow(0);
        buttonWith(again, QStringLiteral("Delete"))->click();
    }
    QCOMPARE(SendPage(settings).findChild<QListWidget*>()->count(), 0); // examples do not return
}

void TestWindow::showsWebView() {
    auto* const page = m_window->findChild<WebPageTab*>();
    QVERIFY(!page->server().running()); // off by default
    m_window->showPage(QStringLiteral("web"));
    auto* const port = page->findChild<QSpinBox*>();
    auto* const on = page->findChild<QCheckBox*>();
    QTcpServer other;
    QVERIFY(other.listen(QHostAddress::LocalHost));
    port->setValue(other.serverPort());
    on->click();
    QVERIFY(!on->isChecked()); // the port is taken, and the window says so
    const auto labels = page->findChildren<QLabel*>();
    QVERIFY(std::ranges::any_of(labels, [](const QLabel* label) {
        return label->text().endsWith(QLatin1String("is taken by another program"));
    }));
    other.close();
    on->click();
    QVERIFY(on->isChecked());
    QVERIFY(page->server().running());
    m_window->startDemo();
    QTcpSocket browser;
    browser.connectToHost(QHostAddress::LocalHost, static_cast<quint16>(page->server().port()));
    browser.write("GET / HTTP/1.1\r\nHost: localhost:" + QByteArray::number(page->server().port()) +
                  "\r\n\r\n");
    QTRY_VERIFY(browser.bytesAvailable() > 500);
    // The choice "local network" never applies to a server that already runs.
    auto* const scope = page->findChild<QComboBox*>();
    scope->setCurrentIndex(1);
    emit scope->activated(1);
    QVERIFY(!page->server().running());
}

void TestWindow::everythingIsTranslated() {
    if (!QFile::exists(QStringLiteral(":/i18n/devicescope_uk.qm"))) {
        QSKIP("Built without the translations");
    }
    m_window->startDemo();
    QTRY_VERIFY(m_window->engine().store()->status().counters.good > 3);
    const auto texts = [this] {
        QStringList result;
        for (const QPushButton* const button : m_window->findChildren<QPushButton*>()) {
            result += button->text();
        }
        for (const QAction* const action : m_window->menuBar()->actions()) {
            result += action->text();
            for (const QAction* const item : action->menu()->actions()) {
                result += item->text();
            }
        }
        const auto* const tabs = m_window->findChild<QTabBar*>();
        for (int i = 0; i < tabs->count(); ++i) {
            result += tabs->tabText(i);
        }
        for (const char* const name : {"valuesView", "logView", "events"}) {
            const auto* const model = child<QTableView>(name)->model();
            for (int i = 0; i < model->columnCount(); ++i) {
                result += model->headerData(i, Qt::Horizontal).toString();
            }
        }
        return result;
    };
    const QStringList english = texts();
    setLanguage("uk");
    const QStringList ukrainian = texts();
    QCOMPARE(ukrainian.size(), english.size());
    for (qsizetype i = 0; i < english.size(); ++i) {
        const bool hasLetters = english[i].contains(QRegularExpression(QStringLiteral("[A-Za-z]")));
        QVERIFY2(!hasLetters || ukrainian[i] != english[i], qPrintable(english[i]));
    }
    QCOMPARE(child<QTableView>("valuesView")->model()->index(1, 0).data().toString(),
             QStringLiteral("Температура"));
    setLanguage("en");
    QCOMPARE(texts(), english);
}

void TestWindow::dialogChecksInput() {
    QSettings settings(m_dir->filePath(QStringLiteral("dialog.ini")), QSettings::IniFormat);
    ConnectionDialog dialog(settings);
    auto* const kind = dialog.findChildren<QComboBox*>().front();
    kind->setCurrentIndex(kind->findText(QStringLiteral("TCP connection")));
    dialog.accept();
    QCOMPARE(dialog.result(), 0); // still open: there is no address
    const auto labels = dialog.findChildren<QLabel*>();
    QVERIFY(std::ranges::any_of(labels, [](const QLabel* label) {
        return label->text() == QLatin1String("Enter the address of the device");
    }));
    for (QLineEdit* const edit : dialog.findChildren<QLineEdit*>()) {
        if (edit->placeholderText() == QLatin1String("192.168.1.50")) {
            edit->setText(QStringLiteral(" device.local "));
        }
    }
    dialog.accept();
    QCOMPARE(dialog.result(), static_cast<int>(QDialog::Accepted));
    const auto* const tcp = std::get_if<TcpSettings>(&dialog.choice().source);
    QVERIFY(tcp != nullptr);
    QCOMPARE(tcp->host, QStringLiteral("device.local"));
    QVERIFY(dialog.choice().policy.silenceLimit == 5s);
}

void TestWindow::dialogShowsMistakeInFormat() {
    QSettings settings(m_dir->filePath(QStringLiteral("dialog.ini")), QSettings::IniFormat);
    ConnectionDialog dialog(settings);
    const QString file = m_dir->filePath(QStringLiteral("мій формат.json"));
    const auto writeFile = [&file](const QByteArray& text) {
        QFile out(file);
        return out.open(QIODevice::WriteOnly) && out.write(text) == text.size();
    };
    QVERIFY(writeFile("{\n  \"name\": \"Mine\",\n  \"fields\": 5\n}"));
    QVERIFY(!dialog.openFormat(file));
    const auto labels = dialog.findChildren<QLabel*>();
    const auto shown = std::ranges::find_if(labels, [](const QLabel* label) {
        return label->text().contains(QLatin1String("Line 1, column 1"));
    });
    QVERIFY(shown != labels.end());
    QVERIFY((*shown)->text().contains(QLatin1String("\"byteOrder\" is missing")));

    QVERIFY(writeFile(R"({ "name": "Mine", "byteOrder": "big", "start": "01",
                           "fields": [ { "name": "a", "type": "u8" } ] })"));
    QVERIFY(dialog.openFormat(file));
    dialog.accept();
    QCOMPARE(dialog.choice().format.name, std::string("Mine"));
}

void TestWindow::dialogRemembersValues() {
    QSettings settings(m_dir->filePath(QStringLiteral("dialog.ini")), QSettings::IniFormat);
    {
        ConnectionDialog dialog(settings);
        auto* const kind = dialog.findChildren<QComboBox*>().front();
        kind->setCurrentIndex(kind->findText(QStringLiteral("UDP packets")));
        for (QDoubleSpinBox* const box : dialog.findChildren<QDoubleSpinBox*>()) {
            if (box->specialValueText() == QLatin1String("off")) {
                box->setValue(0);
            }
        }
        dialog.accept();
        QVERIFY(dialog.choice().policy.silenceLimit == 0s);
    }
    ConnectionDialog again(settings);
    again.accept();
    QVERIFY(std::holds_alternative<UdpSettings>(again.choice().source));
    QVERIFY(again.choice().policy.silenceLimit == 0s);
}

void TestWindow::nothingIsCut_data() {
    QTest::addColumn<QString>("language");
    QTest::addColumn<QSize>("size");
    QTest::addColumn<QString>("state");
    // 853x480 is what a screen of 1280x720 leaves at 150 % scaling.
    for (const char* const language : {"en", "uk"}) {
        for (const QSize size :
             {QSize(853, 480), QSize(1024, 640), QSize(1366, 700), QSize(1920, 1000)}) {
            for (const char* const state :
                 {"empty", "demo", "recording", "waiting", "send", "sessions", "web"}) {
                QTest::addRow("%s %dx%d %s", language, size.width(), size.height(), state)
                    << QString::fromLatin1(language) << size << QString::fromLatin1(state);
            }
        }
    }
}

void TestWindow::nothingIsCut() {
    QFETCH(QString, language);
    QFETCH(QSize, size);
    QFETCH(QString, state);
    setLanguage(language.toLatin1().constData());
    m_window->resize(size);
    if (state == QLatin1String("waiting")) {
        ConnectionChoice choice = simulatorChoice(20);
        std::get<SimulatorSettings>(choice.source).disconnectAfter = 30ms;
        choice.policy.firstPause = 10s;
        m_window->start(choice);
        QTRY_COMPARE(m_window->engine().store()->status().state, LinkState::Waiting);
    } else if (state != QLatin1String("empty")) {
        m_window->start(simulatorChoice(1000));
        m_window->setRecording(state == QLatin1String("recording"));
        QTRY_VERIFY(m_window->engine().store()->status().counters.good > 30);
    }
    m_window->showPage(state);        // does nothing for the states that are not pages
    QTest::qWait(200);                // one refresh of the numbers
    QCOMPARE(m_window->size(), size); // the content does not push the window wider
    // The numbers change all the time; a new text gets its place in the next turn of the loop.
    QStringList cut;
    (void)QTest::qWaitFor([&] { return (cut = cutTexts(*m_window)).isEmpty(); }, 1000);
    const auto* const values = child<QTableView>("valuesView");
    for (int row = 0; row < values->model()->rowCount(); ++row) {
        const QModelIndex index = values->model()->index(row, ValuesModel::Name);
        const int wanted = values->itemDelegate()->sizeHint(QStyleOptionViewItem(), index).width();
        if (wanted > values->visualRect(index).width()) {
            cut += QStringLiteral("name of the field ") + index.data().toString();
        }
    }
    QVERIFY2(cut.isEmpty(), qPrintable(cut.join(QLatin1Char('\n'))));

    QSettings settings(m_dir->filePath(QStringLiteral("dialog.ini")), QSettings::IniFormat);
    ConnectionDialog dialog(settings);
    for (int kind = 0; kind < 3; ++kind) {
        dialog.findChildren<QComboBox*>().front()->setCurrentIndex(kind);
        dialog.show();
        dialog.adjustSize();
        QTest::qWait(1);
        const QStringList cutInDialog = cutTexts(dialog);
        QVERIFY2(cutInDialog.isEmpty(), qPrintable(cutInDialog.join(QLatin1Char('\n'))));
        QVERIFY2(dialog.height() <= 480, qPrintable(QString::number(dialog.height())));
    }
}

void TestWindow::darkAndLightDiffer() {
    m_window->setTheme(ThemeChoice::Light);
    const QImage light = m_window->grab().toImage();
    m_window->setTheme(ThemeChoice::Dark);
    const QImage dark = m_window->grab().toImage();
    QVERIFY(light.pixelColor(light.width() / 2, light.height() / 3).lightness() > 200);
    QVERIFY(dark.pixelColor(dark.width() / 2, dark.height() / 3).lightness() < 60);
}

void TestWindow::drawsLongAndEmptyHistory() {
    const auto store = std::make_shared<LiveStore>(builtInFormats().front().format, 0);
    GraphWidget graph;
    graph.resize(600, 400);
    QVERIFY(!graph.grab().isNull()); // nothing at all
    graph.setStore(store);
    graph.setFieldShown(1, true);
    QVERIFY(!graph.grab().isNull()); // a session without data
    DecodedBatch batch;
    const std::size_t width = store->format().fields.size();
    for (int i = 0; i < 100'000; ++i) { // almost three hours, with not-a-number inside
        batch.times.push_back(100ms * i);
        for (std::size_t j = 0; j < width; ++j) {
            batch.values.push_back(i % 100 == 0 ? std::nan("") : 5.0);
        }
    }
    store->setRecordedTime(10'000s);
    store->apply(batch, {});
    graph.setSpan(1h);
    QElapsedTimer timer;
    timer.start();
    QVERIFY(!graph.grab().isNull());
    QVERIFY2(timer.elapsed() < 2000, qPrintable(QString::number(timer.elapsed())));
}

int main(int argc, char** argv) {
    const QApplication app(argc, argv);
#ifdef Q_OS_WIN
    // The offscreen platform takes the first font of the alphabet, not the one of the system.
    QApplication::setFont(QFont(QStringLiteral("Segoe UI"), 9));
#endif
    TestWindow test;
    return QTest::qExec(&test, argc, argv);
}
#include "tst_window.moc"
