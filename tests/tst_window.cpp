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
#include <QClipboard>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QLineEdit>
#include <QListWidget>
#include <QMenuBar>
#include <QMessageBox>
#include <QPushButton>
#include <QScrollBar>
#include <QSpinBox>
#include <QStatusBar>
#include <QStyleHints>
#include <QTabBar>
#include <QTableView>
#include <QTcpServer>
#include <QTcpSocket>
#include <QToolBar>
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

bool hasColor(const QImage& image, const QRect& where, QRgb color) {
    for (int y = where.top(); y <= where.bottom(); ++y) {
        for (int x = where.left(); x <= where.right(); ++x) {
            if (image.pixel(x, y) == color) {
                return true;
            }
        }
    }
    return false;
}

/// A session with one field, made by hand. `values` are pairs of a time and a value.
std::shared_ptr<LiveStore>
oneField(const char* field, const std::vector<std::pair<Micros, double>>& values, Micros now) {
    const FormatResult format =
        parsePacketFormat(std::string(R"({ "name": "One", "byteOrder": "big", "start": "01",
                                           "fields": [ { "name": "v", )") +
                          field + " } ] }");
    auto store = std::make_shared<LiveStore>(std::get<PacketFormat>(format), 0);
    DecodedBatch batch;
    for (const auto& [at, value] : values) {
        batch.times.push_back(at);
        batch.values.push_back(value);
    }
    store->setRecordedTime(now);
    store->apply(batch, {});
    return store;
}

/// Presses a button of the next question and returns its text. The question blocks the caller, so
/// this has to be prepared before.
void answerNextQuestion(MainWindow& window, const QString& button, int& asked) {
    auto* const timer = new QTimer(&window);
    QObject::connect(timer, &QTimer::timeout, timer, [timer, button, &asked] {
        auto* const box = qobject_cast<QMessageBox*>(QApplication::activeModalWidget());
        if (box == nullptr) {
            if (auto* const dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget())) {
                dialog->reject(); // something else was opened without a question
            }
            return;
        }
        ++asked;
        timer->stop();
        timer->deleteLater();
        for (QAbstractButton* const item : box->buttons()) {
            if (item->text() == button) {
                item->click();
                return;
            }
        }
        box->reject();
    });
    timer->start(10);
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
    void firstScreenKeepsItsButtons();
    void stopKeepsThePicture();
    void recordsAndPlaysBack();
    void asksBeforeEndingARecording_data();
    void asksBeforeEndingARecording();
    void listsTheRunningRecording();
    void exportsFromThePage();
    void pauseAndZoom();
    void choosesFields();
    void keepsChosenFields();
    void largeNumbersFitIntoTheScale();
    void infiniteValueDoesNotHideTheGraph();
    void packetsAloneAreVisible();
    void onlyYesAndNoGetTheirOwnScale();
    void entriesOfTheLogAreWhole();
    void textsOfDevicesAreNotHtml();
    void tabLeavesTheTables();
    void copiesWholeRows();
    void fullCommandListMovesWhole();
    void logStandsStillWhileScrolled();
    void stuckPortDoesNotFreezeTheWindow();
    void sendsSavedCommand();
    void remembersCommands();
    void showsWebView();
    void everythingIsTranslated();
    void dialogChecksInput();
    void dialogShowsMistakeInFormat();
    void dialogRemembersValues();
    void dialogKeepsAMissingFormat();
    void nothingIsCut_data();
    void nothingIsCut();
    void darkAndLightDiffer();
    void followsTheThemeOfTheSystem();
    void textsHaveEnoughContrast();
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
    const auto drawn = [&] {
        const QImage image = graph->grab().toImage();
        return hasColor(image, image.rect().adjusted(80, 0, 0, 0), color);
    };
    QTRY_VERIFY(drawn());
}

/// A click takes a tenth of a second. A button that is hidden and shown by a timer loses it.
void TestWindow::firstScreenKeepsItsButtons() {
    auto* const bar = m_window->findChild<QToolBar*>();
    QPushButton* const demo = buttonWith(*bar, QStringLiteral("Start demo"));
    QVERIFY(demo != nullptr);
    QTest::mousePress(demo, Qt::LeftButton);
    QTest::qWait(400);
    QTest::mouseRelease(demo, Qt::LeftButton);
    QVERIFY(m_window->engine().running());
}

void TestWindow::stopKeepsThePicture() {
    m_window->start(simulatorChoice(100));
    auto* const graph = m_window->findChild<GraphWidget*>();
    graph->setSpan(1s);
    QTRY_VERIFY(m_window->engine().store()->status().counters.good > 20);
    buttonWith(*m_window, QStringLiteral("Stop"))->click();
    QVERIFY(!m_window->engine().running());
    QTest::qWait(300); // the worker reports the stop once more
    const Micros stoppedAt = m_window->engine().store()->now();
    const QImage before = graph->grab().toImage();
    QTest::qWait(1500); // longer than the visible time
    QTest::mouseMove(graph, graph->rect().center());
    QEvent leave(QEvent::Leave);
    QCoreApplication::sendEvent(graph, &leave);
    QCOMPARE(graph->grab().toImage(), before);
    QVERIFY(m_window->engine().store()->now() == stoppedAt);
    QCOMPARE(m_window->engine().store()->status().packetsPerSecond, 0.0);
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

void TestWindow::asksBeforeEndingARecording_data() {
    QTest::addColumn<QString>("action");
    QTest::newRow("demo") << QStringLiteral("demo");
    QTest::newRow("connect") << QStringLiteral("connect");
    QTest::newRow("play") << QStringLiteral("play");
    QTest::newRow("close") << QStringLiteral("close");
}

void TestWindow::asksBeforeEndingARecording() {
    QFETCH(QString, action);
    // A finished recording to play, and then a running one.
    m_window->start(simulatorChoice(200));
    m_window->setRecording(true);
    QTRY_VERIFY(m_window->engine().recording()->bytes > 100);
    m_window->setRecording(false);
    auto* const page = m_window->findChild<SessionsPage*>();
    auto* const table = page->findChild<QTableView*>();
    QTRY_COMPARE(table->model()->index(0, SessionsModel::State).data().toString(),
                 QStringLiteral("complete"));
    m_window->setRecording(true);
    QTRY_COMPARE(table->model()->rowCount(), 2);
    m_window->showPage(QStringLiteral("sessions"));

    const auto act = [&] {
        if (action == QLatin1String("close")) {
            m_window->close();
        } else if (action == QLatin1String("play")) {
            table->selectRow(1);
            emit table->doubleClicked(table->model()->index(1, 0));
        } else {
            const QString text = action == QLatin1String("demo") ? QStringLiteral("Start demo")
                                                                 : QStringLiteral("Connect…");
            for (QAction* const item : m_window->menuBar()->actions().front()->menu()->actions()) {
                if (item->text() == text) {
                    item->trigger();
                }
            }
        }
    };
    int asked = 0;
    const auto store = m_window->engine().store();
    answerNextQuestion(*m_window, QStringLiteral("Keep recording"), asked);
    act();
    QCOMPARE(asked, 1);
    QVERIFY(m_window->isVisible());
    QCOMPARE(m_window->engine().store(), store); // the same session goes on
    QVERIFY(m_window->engine().recording()->state == RecorderStatus::State::Recording);
    if (action == QLatin1String("connect")) {
        return; // the next window would be the dialog itself
    }
    answerNextQuestion(*m_window, QStringLiteral("End the recording"), asked);
    act();
    QCOMPARE(asked, 2);
    QVERIFY(!m_window->isVisible() || m_window->engine().store() != store);
}

void TestWindow::listsTheRunningRecording() {
    m_window->showPage(QStringLiteral("sessions"));
    auto* const page = m_window->findChild<SessionsPage*>();
    const auto* const model = page->findChild<QTableView*>()->model();
    m_window->start(simulatorChoice(100));
    m_window->setRecording(true);
    QTRY_COMPARE(model->rowCount(), 1);
    QCOMPARE(model->index(0, SessionsModel::State).data().toString(),
             QStringLiteral("recording now"));
    for (const QLabel* const label : page->findChildren<QLabel*>()) {
        QVERIFY(!label->accessibleName().startsWith(QLatin1String("No recordings yet")));
    }
    // Playing it would end it.
    QVERIFY(!buttonWith(*page, QStringLiteral("Play"))->isEnabled());
    QVERIFY(!buttonWith(*page, QStringLiteral("Export…"))->isEnabled());
    m_window->setRecording(false);
    QTRY_COMPARE(model->index(0, SessionsModel::State).data().toString(),
                 QStringLiteral("complete"));
    QTRY_VERIFY(buttonWith(*page, QStringLiteral("Play"))->isEnabled());

    // An open session of nobody here: another window records it, or the program was killed.
    SessionsModel other;
    other.setSessions({SessionInfo{.id = 7}}, 0);
    QCOMPARE(other.index(0, SessionsModel::State).data().toString(),
             QStringLiteral("not finished"));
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
            return label->accessibleName().startsWith(QLatin1String("The export failed: "));
        });
    };
    QTRY_VERIFY(failed());
    // Reading the list again does not wipe the result.
    QSignalSpy read(page->findChild<QTableView*>()->model(), &QAbstractItemModel::modelReset);
    page->reload(0);
    QTRY_VERIFY(read.count() > 0);
    QVERIFY(failed());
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
            return label->accessibleName().contains(QLatin1String("make the window taller"));
        });
    };
    QTRY_VERIFY(said());
    m_window->resize(1200, 1100);
    QTRY_VERIFY(!said());
}

void TestWindow::keepsChosenFields() {
    m_window->start(simulatorChoice(20));
    auto* const graph = m_window->findChild<GraphWidget*>();
    auto* const model = child<QTableView>("valuesView")->model();
    for (const int row : {1, 3, 4}) {
        QVERIFY(model->setData(model->index(row, 0), Qt::Unchecked, Qt::CheckStateRole));
    }
    QVERIFY(model->setData(model->index(5, 0), Qt::Checked, Qt::CheckStateRole));
    const std::set<std::size_t> chosen{2, 5};
    QCOMPARE(graph->fields(), chosen);
    m_window->stop();
    m_window->start(simulatorChoice(50)); // the same device
    QCOMPARE(graph->fields(), chosen);
    ConnectionChoice other = simulatorChoice(20);
    other.format = builtInFormats().back().format;
    m_window->start(other);
    QCOMPARE(graph->fields(), (std::set<std::size_t>{1, 2, 3, 4}));
}

/// Ten digits need more than the usual margin; without it the first ones are cut off, and the
/// scale shows a wrong number.
void TestWindow::largeNumbersFitIntoTheScale() {
    std::vector<std::pair<Micros, double>> values;
    for (int i = 0; i < 100; ++i) {
        values.emplace_back(100ms * i, 1'234'567'890.0 + i);
    }
    GraphWidget graph;
    graph.resize(600, 400);
    graph.setStore(oneField(R"("type": "u32")", values, 10s));
    graph.setFieldShown(0, true);
    const QImage image = graph.grab().toImage();
    const QRgb empty = Theme::current().panel.rgb();
    for (int y = 0; y < image.height(); ++y) {
        QCOMPARE(image.pixel(0, y), empty);
        QCOMPARE(image.pixel(1, y), empty);
    }
}

void TestWindow::infiniteValueDoesNotHideTheGraph() {
    std::vector<std::pair<Micros, double>> values;
    for (int i = 0; i < 100; ++i) {
        const bool broken = i == 50;
        values.emplace_back(100ms * i,
                            broken ? std::numeric_limits<double>::infinity() : 20 + 0.01 * i);
    }
    GraphWidget graph;
    graph.resize(600, 400);
    graph.setSpan(10s);
    graph.setStore(oneField(R"("type": "f32")", values, 10s));
    graph.setFieldShown(0, true);
    const QImage image = graph.grab().toImage();
    QVERIFY(hasColor(image, QRect(80, 30, 500, 330), Theme::current().line(0).rgb()));
}

/// Ten packets a second and then one in five seconds.
void TestWindow::packetsAloneAreVisible() {
    std::vector<std::pair<Micros, double>> values;
    for (int i = 0; i < 100; ++i) {
        values.emplace_back(100ms * i, 20 + 0.01 * i);
    }
    for (int i = 1; i <= 4; ++i) {
        values.emplace_back(10s + 5s * i, 20.5);
    }
    GraphWidget graph;
    graph.resize(600, 400);
    graph.setSpan(32s);
    graph.setStore(oneField(R"("type": "f32")", values, 31s));
    graph.setFieldShown(0, true);
    const QImage image = graph.grab().toImage();
    for (const int at : {15, 20, 25, 30}) { // the picture ends at 31 s, 14 pixels from the edge
        const int x = 586 - (31 - at) * (586 - 62) / 32;
        QVERIFY2(hasColor(image, QRect(x - 4, 30, 9, 330), Theme::current().line(0).rgb()),
                 qPrintable(QString::number(at)));
    }
}

void TestWindow::onlyYesAndNoGetTheirOwnScale() {
    const auto drawn = [](const char* field, double value) {
        GraphWidget graph;
        graph.resize(600, 300);
        graph.setSpan(10s);
        std::vector<std::pair<Micros, double>> values;
        for (int i = 0; i < 100; ++i) {
            values.emplace_back(100ms * i, value);
        }
        graph.setStore(oneField(field, values, 10s));
        graph.setFieldShown(0, true);
        return graph.grab().toImage();
    };
    // The states 1 and 2 of a valve: a number, and it must not lie outside of the scale.
    const QImage valve = drawn(R"("type": "bool", "offset": 1)", 2);
    QVERIFY(hasColor(valve, QRect(80, 30, 500, 230), Theme::current().line(0).rgb()));
    const auto store = oneField(R"("type": "bool", "offset": 1)", {}, 0s);
    QCOMPARE(fieldValue(store->format().fields[0], 2), QStringLiteral("2"));

    // A value that stands at 0.65 has a scale that ends exactly where the one of "yes" ends.
    const QImage number = drawn(R"("type": "f64", "decimals": 2)", 0.65);
    const QRgb empty = Theme::current().panel.rgb();
    int lines = 0;
    for (int y = 30; y < 270; ++y) {
        lines += number.pixel(300, y) != empty && number.pixel(300, y - 1) == empty ? 1 : 0;
    }
    // Several marks and the value itself, and not one mark at 1.
    QVERIFY2(lines >= 4, qPrintable(QString::number(lines)));
}

void TestWindow::entriesOfTheLogAreWhole() {
    m_window->start(simulatorChoice(50));
    auto* const log = child<QTableView>("logView");
    QTRY_VERIFY(log->model()->rowCount() > 3);
    LogModel model;
    model.setStore(m_window->engine().store());
    model.refresh();
    const auto wholeText = [&model] {
        QString text = model.index(0, LogModel::Data).data(Qt::ToolTipRole).toString();
        return text.remove(QStringLiteral("<pre>")).remove(QStringLiteral("</pre>")).simplified();
    };
    QCOMPARE(wholeText(), model.index(0, LogModel::Data).data().toString());
    model.setView(LogModel::View::Binary);
    QCOMPARE(wholeText(), model.index(0, LogModel::Data).data().toString());
    // Lines of eight bytes, 71 characters: the end of the packet is on the screen too.
    const QString tip = model.index(0, LogModel::Data).data(Qt::ToolTipRole).toString();
    for (const QString& line : tip.split(QLatin1Char('\n'))) {
        QVERIFY2(line.size() <= 71 + 6, qPrintable(line));
    }
}

/// A description from the internet or a device may send tags. Qt would obey them and load
/// pictures from other computers.
void TestWindow::textsOfDevicesAreNotHtml() {
    const QString file = m_dir->filePath(QStringLiteral("tags.json"));
    QFile out(file);
    QVERIFY(out.open(QIODevice::WriteOnly));
    out.write(R"({ "name": "Pump <b>1</b>", "description": "R&D <i>x</i>", "byteOrder": "big",
                   "start": "01", "fields": [ { "name": "a", "type": "u8", "unit": "&",
                   "label": "<img src=\"file://host/share/a.png\">" } ] })");
    out.close();
    QSettings settings(m_dir->filePath(QStringLiteral("dialog.ini")), QSettings::IniFormat);
    ConnectionDialog dialog(settings);
    QVERIFY(dialog.openFormat(file));
    int found = 0;
    for (const QLabel* const label : dialog.findChildren<QLabel*>()) {
        if (label->text().contains(QLatin1String("<img"))) {
            QCOMPARE(label->textFormat(), Qt::PlainText);
            QVERIFY(label->toolTip().contains(QLatin1String("R&amp;D &lt;i&gt;")));
            ++found;
        }
    }
    QCOMPARE(found, 1);
    ConnectionChoice choice = simulatorChoice(50);
    choice.format = std::get<PacketFormat>(loadPacketFormat(QFileInfo(file).filesystemFilePath()));
    m_window->start(choice);
    QTRY_VERIFY(m_window->engine().store()->status().counters.good > 1);
    for (const QWidget* const widget : m_window->findChildren<QWidget*>()) {
        const auto* const label = qobject_cast<const QLabel*>(widget);
        QVERIFY2(!widget->toolTip().contains(QLatin1String("<b>1")), qPrintable(widget->toolTip()));
        if (label != nullptr && label->text().contains(QLatin1String("<b>1"))) {
            QCOMPARE(label->textFormat(), Qt::PlainText);
        }
    }
    const QVariant tip =
        child<QTableView>("valuesView")->model()->index(0, 0).data(Qt::ToolTipRole);
    QVERIFY(tip.toString().contains(QLatin1String("&lt;img")));

    CommandsModel commands;
    commands.setRecords({CommandRecord{.state = CommandState::Replied, .reply = "<b>1</b> & 2"}});
    const QString answer =
        commands.index(0, CommandsModel::Result).data(Qt::ToolTipRole).toString();
    QVERIFY2(answer.contains(QLatin1String("&lt;b&gt;1&lt;/b&gt; &amp; 2")), qPrintable(answer));
}

void TestWindow::tabLeavesTheTables() {
    m_window->start(simulatorChoice(100));
    QVERIFY(QTest::qWaitForWindowActive(m_window.get()));
    QTRY_VERIFY(child<QTableView>("logView")->model()->rowCount() > 5);
    for (QTableView* const table : m_window->findChildren<QTableView*>()) {
        QVERIFY2(!table->tabKeyNavigation(), qPrintable(table->objectName()));
    }
    auto* const values = child<QTableView>("valuesView");
    values->setFocus();
    QCOMPARE(QApplication::focusWidget(), values);
    QTest::keyClick(values, Qt::Key_Tab);
    QVERIFY(QApplication::focusWidget() != values);
}

void TestWindow::copiesWholeRows() {
    m_window->start(simulatorChoice(100));
    QVERIFY(QTest::qWaitForWindowActive(m_window.get()));
    auto* const log = child<QTableView>("logView");
    QTRY_VERIFY(log->model()->rowCount() > 5);
    m_window->stop();
    log->setFocus();
    log->clearSelection();
    for (const int row : {2, 0, 1}) { // the order of the rows counts, not the one of the clicks
        log->selectionModel()->select(log->model()->index(row, 0),
                                      QItemSelectionModel::Select | QItemSelectionModel::Rows);
    }
    QTest::keyClick(log, Qt::Key_C, Qt::ControlModifier);
    const QStringList lines = QGuiApplication::clipboard()->text().split(QLatin1Char('\n'));
    QCOMPARE(lines.size(), 3);
    for (int row = 0; row < 3; ++row) {
        const QStringList cells = lines[row].split(QLatin1Char('\t'));
        QCOMPARE(cells.size(), static_cast<qsizetype>(LogModel::ColumnCount));
        QCOMPARE(cells.first(), log->model()->index(row, LogModel::Number).data().toString());
        QCOMPARE(cells.last(), log->model()->index(row, LogModel::Data).data().toString());
    }
    // The same is in the menu of the right button.
    QCOMPARE(log->contextMenuPolicy(), Qt::ActionsContextMenu);
    QCOMPARE(log->actions().front()->text(), QStringLiteral("Copy the rows"));
}

/// The list keeps 200 commands. After that every new one moves all rows by one.
void TestWindow::fullCommandListMovesWhole() {
    std::vector<CommandRecord> records;
    for (std::uint64_t id = 1; id <= LiveStore::kCommands; ++id) {
        records.push_back({.id = id, .name = std::to_string(id)});
    }
    CommandsModel model;
    model.setRecords(records);
    records.erase(records.begin());
    records.push_back({.id = LiveStore::kCommands + 1, .name = "new"});
    const QSignalSpy changed(&model, &QAbstractItemModel::dataChanged);
    const QSignalSpy reset(&model, &QAbstractItemModel::modelReset);
    model.setRecords(records);
    QCOMPARE(model.index(0, CommandsModel::Name).data().toString(), QStringLiteral("new"));
    if (reset.isEmpty()) {
        QCOMPARE(changed.size(), 1);
        QCOMPARE(changed.front().at(0).toModelIndex().column(), 0);
        QCOMPARE(changed.front().at(1).toModelIndex().column(), CommandsModel::ColumnCount - 1);
    }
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
    m_window->setRecording(true);
    QTRY_VERIFY(m_window->engine().recording()->bytes > 100);
    m_window->setRecording(false);
    const auto* const sessions =
        m_window->findChild<SessionsPage*>()->findChild<QTableView*>()->model();
    QTRY_COMPARE(sessions->index(0, SessionsModel::State).data().toString(),
                 QStringLiteral("complete"));
    QTRY_VERIFY(buttonWith(*m_window, QStringLiteral("Record")) != nullptr);
    QCOMPARE(sessions->index(0, SessionsModel::Source).data().toString(),
             QStringLiteral("Simulator"));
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
        result += m_window->findChild<GraphWidget*>()->accessibleName();
        for (const QLabel* const label : m_window->findChildren<QLabel*>()) {
            if (label->accessibleName() == QLatin1String("Weather station") ||
                label->accessibleName() == QStringLiteral("Метеостанція")) {
                result += label->accessibleName(); // the line next to the state
            }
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
    QCOMPARE(sessions->index(0, SessionsModel::Source).data().toString(),
             QStringLiteral("Симулятор"));
    QCOMPARE(sessions->index(0, SessionsModel::Format).data().toString(),
             QStringLiteral("Метеостанція"));
    QCOMPARE(sourceText(QStringLiteral("COM5, 9600 baud")), QStringLiteral("COM5, 9600 бод"));
    QVERIFY(child<QTableView>("valuesView")
                ->model()
                ->index(3, ValuesModel::Value)
                .data()
                .toString()
                .endsWith(QStringLiteral(" гПа")));
    QCOMPARE(translated(Message("%1 is above the limit: %2", {"Pressure", "1041.0 hPa"}),
                        &builtInFormats().front().format),
             QStringLiteral("Тиск: вище межі, 1041.0 гПа"));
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
        auto* const raise = dialog.findChild<QCheckBox*>();
        QCOMPARE(raise->text(), QStringLiteral("Raise DTR and RTS"));
        QVERIFY(raise->isChecked()); // many boards send nothing without it
        raise->setChecked(false);
        dialog.accept();
        QVERIFY(dialog.choice().policy.silenceLimit == 0s);
    }
    ConnectionDialog again(settings);
    QVERIFY(!again.findChild<QCheckBox*>()->isChecked());
    again.accept();
    QVERIFY(std::holds_alternative<UdpSettings>(again.choice().source));
    QVERIFY(again.choice().policy.silenceLimit == 0s);
}

/// The stick with the description is not plugged in today. The program must not go on with another
/// format as if nothing had happened, and it must not forget the file.
void TestWindow::dialogKeepsAMissingFormat() {
    QSettings settings(m_dir->filePath(QStringLiteral("dialog.ini")), QSettings::IniFormat);
    const QString file = m_dir->filePath(QStringLiteral("my-device.json"));
    const QString hidden = m_dir->filePath(QStringLiteral("hidden.json"));
    QFile out(file);
    QVERIFY(out.open(QIODevice::WriteOnly));
    out.write(R"({ "name": "Mine", "byteOrder": "big", "start": "01",
                   "fields": [ { "name": "a", "type": "u8" } ] })");
    out.close();
    {
        ConnectionDialog dialog(settings);
        QVERIFY(dialog.openFormat(file));
        dialog.accept();
        QCOMPARE(dialog.result(), static_cast<int>(QDialog::Accepted));
    }
    QVERIFY(QFile::rename(file, hidden));
    {
        ConnectionDialog dialog(settings);
        const auto labels = dialog.findChildren<QLabel*>();
        QVERIFY(std::ranges::any_of(labels, [](const QLabel* label) {
            return label->property("error").toBool() &&
                   label->text().contains(QLatin1String("my-device.json"));
        }));
        dialog.accept();
        QCOMPARE(dialog.result(), 0);         // still open
        QVERIFY(QFile::rename(hidden, file)); // now the stick is in
        dialog.accept();
        QCOMPARE(dialog.result(), static_cast<int>(QDialog::Accepted));
        QCOMPARE(dialog.choice().format.name, std::string("Mine"));
        QVERIFY(QFile::rename(file, hidden));
    }
    {
        // Another format may be chosen, and the file is still remembered.
        ConnectionDialog dialog(settings);
        for (QComboBox* const box : dialog.findChildren<QComboBox*>()) {
            if (const int index = box->findText(QStringLiteral("Weather station")); index >= 0) {
                box->setCurrentIndex(index);
            }
        }
        dialog.accept();
        QCOMPARE(dialog.result(), static_cast<int>(QDialog::Accepted));
        QCOMPARE(dialog.choice().format.name, std::string("Weather station"));
        QCOMPARE(settings.value(QStringLiteral("connection/formatFile")).toString(), file);
    }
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
    auto* const kinds = dialog.findChildren<QComboBox*>().front();
    for (int kind = 0; kind < kinds->count(); ++kind) {
        kinds->setCurrentIndex(kind);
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

void TestWindow::followsTheThemeOfTheSystem() {
    // The offscreen platform has no theme of its own, so the test speaks for the system.
    QStyleHints* const system = QGuiApplication::styleHints();
    m_window->setTheme(ThemeChoice::System);
    const bool before = Theme::current().dark;
    emit system->colorSchemeChanged(before ? Qt::ColorScheme::Light : Qt::ColorScheme::Dark);
    QCOMPARE(Theme::current().dark, !before);
    emit system->colorSchemeChanged(before ? Qt::ColorScheme::Dark : Qt::ColorScheme::Light);
    QCOMPARE(Theme::current().dark, before);
    m_window->setTheme(ThemeChoice::Light); // a choice of the user is stronger
    emit system->colorSchemeChanged(Qt::ColorScheme::Dark);
    QVERIFY(!Theme::current().dark);
}

/// The usual limit for text of a normal size is 4.5 to 1.
void TestWindow::textsHaveEnoughContrast() {
    const auto brightness = [](const QColor& color) {
        const auto part = [](double value) {
            return value <= 0.04045 ? value / 12.92 : std::pow((value + 0.055) / 1.055, 2.4);
        };
        return 0.2126 * part(color.redF()) + 0.7152 * part(color.greenF()) +
               0.0722 * part(color.blueF());
    };
    const auto contrast = [&brightness](const QColor& one, const QColor& two) {
        const auto [dark, light] = std::minmax({brightness(one), brightness(two)});
        return (light + 0.05) / (dark + 0.05);
    };
    for (const ThemeChoice choice : {ThemeChoice::Light, ThemeChoice::Dark}) {
        m_window->setTheme(choice);
        const Theme& theme = Theme::current();
        QVERIFY(contrast(Qt::white, theme.fill) >= 4.5);
        QVERIFY(contrast(QApplication::palette().color(QPalette::HighlightedText),
                         QApplication::palette().color(QPalette::Highlight)) >= 4.5);
        for (const QColor& text : {theme.text, theme.muted, theme.goodText, theme.badText}) {
            QVERIFY2(contrast(text, theme.panel) >= 4.5, qPrintable(text.name()));
        }
    }
    // The button itself, not only the colour in the list.
    auto* const start = buttonWith(*m_window, QStringLiteral("Start demo"));
    QVERIFY(start != nullptr);
    const QPushButton* primary = nullptr;
    for (const QPushButton* const button : m_window->findChildren<QPushButton*>()) {
        if (button->property("primary").toBool() && button->isVisibleTo(m_window.get())) {
            primary = button;
        }
    }
    QVERIFY(primary != nullptr);
    const QImage image = const_cast<QPushButton*>(primary)->grab().toImage();
    QCOMPARE(image.pixelColor(image.width() / 2, 4), Theme::current().fill);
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
