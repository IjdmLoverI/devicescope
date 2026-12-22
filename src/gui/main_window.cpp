#include "gui/main_window.h"

#include "gui/graph_widget.h"
#include "gui/send_page.h"
#include "gui/sessions_page.h"
#include "gui/text.h"
#include "gui/web_page_tab.h"

#include <QAction>
#include <QActionGroup>
#include <QBoxLayout>
#include <QCloseEvent>
#include <QComboBox>
#include <QDir>
#include <QHeaderView>
#include <QLibraryInfo>
#include <QLocale>
#include <QMenuBar>
#include <QMessageBox>
#include <QPushButton>
#include <QScrollBar>
#include <QSplitter>
#include <QStackedWidget>
#include <QStatusBar>
#include <QStyle>
#include <QStyleHints>
#include <QTabBar>
#include <QTabWidget>
#include <QTableView>
#include <QToolBar>

namespace ds {

namespace {

/// The graph moves smoothly at this pace; the eye does not see more, and it leaves the processor
/// alone.
constexpr std::chrono::milliseconds kFast{40};
/// Numbers that change more often cannot be read.
constexpr std::chrono::milliseconds kSlow{150};

QTableView* makeTable(QAbstractItemModel* model, const QString& name) {
    auto* const view = new QTableView;
    view->setObjectName(name);
    view->setModel(model);
    setUpTable(*view);
    view->setVerticalScrollMode(QAbstractItemView::ScrollPerItem);
    view->verticalHeader()->setSectionResizeMode(QHeaderView::Fixed);
    view->verticalHeader()->setDefaultSectionSize(view->fontMetrics().height() + 8);
    return view;
}

bool atEnd(const QTableView* view) {
    const QScrollBar* const bar = view->verticalScrollBar();
    return bar->value() >= bar->maximum() - 1;
}

} // namespace

MainWindow::MainWindow(const QString& dataFolder, QWidget* parent)
    : QMainWindow(parent), m_dataFolder(dataFolder),
      m_settings(QDir(dataFolder).filePath(QStringLiteral("settings.ini")), QSettings::IniFormat),
      m_current(std::make_shared<CurrentStore>()), m_values(new ValuesModel(this)),
      m_log(new LogModel(this)), m_events(new EventsModel(this)) {
    setWindowTitle(QStringLiteral("DeviceScope"));
    buildMenus();
    buildToolBar();
    buildLayout();
    buildStatusStrip();

    setTheme(static_cast<ThemeChoice>(m_settings.value(QStringLiteral("theme"), 0).toInt()));
    const bool systemUkrainian = QLocale::system().language() == QLocale::Ukrainian;
    setLanguage(m_settings
                    .value(QStringLiteral("language"),
                           systemUkrainian ? QStringLiteral("uk") : QStringLiteral("en"))
                    .toString());
    setTexts();
    resize(1180, 760);
    restoreGeometry(m_settings.value(QStringLiteral("geometry")).toByteArray());
    m_columns->restoreState(m_settings.value(QStringLiteral("columns")).toByteArray());
    m_rows->restoreState(m_settings.value(QStringLiteral("rows")).toByteArray());

    connect(m_values, &ValuesModel::shownChanged, m_graph, &GraphWidget::setFieldShown);
    connect(m_graph, &GraphWidget::viewChanged, this, &MainWindow::updateGraphControls);
    connect(QGuiApplication::styleHints(), &QStyleHints::colorSchemeChanged, this,
            [this](Qt::ColorScheme scheme) {
                const bool dark = scheme == Qt::ColorScheme::Dark;
                if (m_theme == ThemeChoice::System && dark != Theme::current().dark) {
                    applyColors(*qApp, dark);
                }
            });
    connect(&m_fastTimer, &QTimer::timeout, this, &MainWindow::refreshFast);
    connect(&m_slowTimer, &QTimer::timeout, this, &MainWindow::refreshSlow);
    m_fastTimer.start(kFast);
    m_slowTimer.start(kSlow);
    m_sessions->reload(0);
    updateButtons();
    refreshSlow();
}

MainWindow::~MainWindow() = default;

QString MainWindow::recordingsFile() const {
    return QDir(m_dataFolder).filePath(QStringLiteral("recordings.sqlite"));
}

// --- Building ---

void MainWindow::buildMenus() {
    m_sessionMenu = menuBar()->addMenu(QString());
    m_demoAction =
        m_sessionMenu->addAction(QString(), QKeySequence(Qt::Key_F5), this, &MainWindow::askDemo);
    m_connectAction = m_sessionMenu->addAction(QString(), QKeySequence(Qt::CTRL | Qt::Key_N), this,
                                               &MainWindow::askConnection);
    m_stopAction = m_sessionMenu->addAction(QString(), QKeySequence(Qt::CTRL | Qt::Key_Period),
                                            this, &MainWindow::stop);
    m_recordAction = m_sessionMenu->addAction(QString(), QKeySequence(Qt::CTRL | Qt::Key_R));
    m_recordAction->setCheckable(true);
    connect(m_recordAction, &QAction::triggered, this, &MainWindow::setRecording);
    m_sessionMenu->addSeparator();
    m_quitAction = m_sessionMenu->addAction(QString(), QKeySequence(Qt::CTRL | Qt::Key_Q), this,
                                            &QWidget::close);

    m_viewMenu = menuBar()->addMenu(QString());
    m_themeMenu = m_viewMenu->addMenu(QString());
    m_themes = new QActionGroup(this);
    for (const ThemeChoice choice : {ThemeChoice::System, ThemeChoice::Light, ThemeChoice::Dark}) {
        QAction* const action = m_themeMenu->addAction(QString());
        action->setCheckable(true);
        action->setData(static_cast<int>(choice));
        m_themes->addAction(action);
        connect(action, &QAction::triggered, this, [this, choice] { setTheme(choice); });
    }
    m_languageMenu = m_viewMenu->addMenu(QString());
    m_languages = new QActionGroup(this);
    for (const auto& [code, name] :
         {std::pair{QStringLiteral("en"), QStringLiteral("English")},
          std::pair{QStringLiteral("uk"), QStringLiteral("Українська")}}) {
        QAction* const action = m_languageMenu->addAction(name);
        action->setCheckable(true);
        action->setData(code);
        m_languages->addAction(action);
        connect(action, &QAction::triggered, this,
                [this, language = code] { setLanguage(language); });
    }

    m_helpMenu = menuBar()->addMenu(QString());
    m_aboutAction = m_helpMenu->addAction(QString(), this, &MainWindow::showAbout);
    m_aboutQtAction = m_helpMenu->addAction(QString(), qApp, &QApplication::aboutQt);
}

void MainWindow::buildToolBar() {
    auto* const bar = new QToolBar(this);
    bar->setObjectName(QStringLiteral("toolBar"));
    bar->setMovable(false);
    bar->setContextMenuPolicy(Qt::PreventContextMenu);
    addToolBar(bar);
    m_demoButton = new QPushButton;
    m_connectButton = new QPushButton;
    m_stopButton = new QPushButton;
    m_recordButton = new QPushButton;
    m_recordButton->setCheckable(true);
    bar->addWidget(m_demoButton);
    bar->addWidget(m_connectButton);
    bar->addWidget(m_stopButton);
    bar->addWidget(m_recordButton);
    bar->addSeparator();
    connect(m_demoButton, &QPushButton::clicked, this, &MainWindow::askDemo);
    connect(m_connectButton, &QPushButton::clicked, this, &MainWindow::askConnection);
    connect(m_stopButton, &QPushButton::clicked, this, &MainWindow::stop);
    connect(m_recordButton, &QPushButton::clicked, this, &MainWindow::setRecording);

    m_stateMark = new QLabel;
    m_stateMark->setFixedSize(12, 12);
    m_state = new QLabel;
    m_state->setTextFormat(Qt::PlainText);
    QFont bold = m_state->font();
    bold.setWeight(QFont::DemiBold);
    m_state->setFont(bold);
    m_detail = new ElidedLabel;
    m_detail->setProperty("muted", true);
    auto* const state = new QWidget;
    auto* const row = new QHBoxLayout(state);
    row->setContentsMargins(6, 0, 0, 0);
    row->addWidget(m_stateMark);
    row->addWidget(m_state);
    row->addWidget(m_detail, 1);
    state->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    bar->addWidget(state);
}

void MainWindow::buildStatusStrip() {
    statusBar()->setSizeGripEnabled(false);
    statusBar()->setContentsMargins(6, 0, 8, 0);
    m_recordingText = new ElidedLabel;
    m_counters = new QLabel;
    statusBar()->addWidget(m_recordingText, 1);
    statusBar()->addPermanentWidget(m_counters);
}

QWidget* MainWindow::buildGraphPage() {
    m_graph = new GraphWidget;
    m_pause = new QPushButton;
    m_pause->setCheckable(true);
    connect(m_pause, &QPushButton::clicked, this,
            [this](bool paused) { m_graph->setFollowing(!paused); });
    m_span = new QComboBox;
    m_span->setSizeAdjustPolicy(QComboBox::AdjustToContents);
    for (const int seconds : {5, 10, 30, 60, 300, 900, 3600}) {
        m_span->addItem(QString(), seconds);
    }
    connect(m_span, &QComboBox::activated, this,
            [this] { m_graph->setSpan(std::chrono::seconds(m_span->currentData().toInt())); });
    m_graphHint = new ElidedLabel;
    m_graphHint->setProperty("muted", true);

    auto* const page = new QWidget;
    page->setObjectName(QStringLiteral("graphPage"));
    auto* const row = new QHBoxLayout;
    row->setContentsMargins(8, 8, 8, 0);
    row->addWidget(m_pause);
    row->addWidget(m_span);
    row->addWidget(m_graphHint, 1);
    auto* const layout = new QVBoxLayout(page);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(4);
    layout->addLayout(row);
    layout->addWidget(m_graph, 1);
    return page;
}

QWidget* MainWindow::buildWelcomePage() {
    m_welcomeTitle = new QLabel;
    m_welcomeTitle->setProperty("heading", true);
    m_welcomeTitle->setAlignment(Qt::AlignCenter);
    m_welcomeText = new QLabel;
    m_welcomeText->setWordWrap(true);
    m_welcomeText->setAlignment(Qt::AlignCenter);
    m_welcomeText->setProperty("muted", true);
    m_welcomeText->setMaximumWidth(460);
    m_welcomeDemo = new QPushButton;
    m_welcomeDemo->setProperty("primary", true);
    m_welcomeConnect = new QPushButton;
    connect(m_welcomeDemo, &QPushButton::clicked, this, &MainWindow::askDemo);
    connect(m_welcomeConnect, &QPushButton::clicked, this, &MainWindow::askConnection);

    auto* const page = new QWidget;
    page->setObjectName(QStringLiteral("panel"));
    page->setAttribute(Qt::WA_StyledBackground);
    auto* const buttons = new QHBoxLayout;
    buttons->addStretch(1);
    buttons->addWidget(m_welcomeDemo);
    buttons->addWidget(m_welcomeConnect);
    buttons->addStretch(1);
    auto* const text = new QHBoxLayout;
    text->addStretch(1);
    text->addWidget(m_welcomeText, 100);
    text->addStretch(1);
    auto* const layout = new QVBoxLayout(page);
    layout->addStretch(1);
    layout->addWidget(m_welcomeTitle);
    layout->addSpacing(4);
    layout->addLayout(text);
    layout->addSpacing(10);
    layout->addLayout(buttons);
    layout->addStretch(1);
    return page;
}

QWidget* MainWindow::buildLogPage() {
    m_logView = makeTable(m_log, QStringLiteral("logView"));
    // Wide enough for both languages.
    const QFontMetrics metrics = m_logView->fontMetrics();
    const auto width = [&metrics](const char* sample) {
        return metrics.horizontalAdvance(QString::fromUtf8(sample)) + 24;
    };
    m_logView->setColumnWidth(LogModel::Number, width("00000000"));
    m_logView->setColumnWidth(LogModel::Time, width("00:00:00.000"));
    m_logView->setColumnWidth(LogModel::Kind, width("← bad checksum"));
    m_logView->setColumnWidth(LogModel::Size, width("Байтів"));
    m_logMode = new QComboBox;
    m_logMode->setSizeAdjustPolicy(QComboBox::AdjustToContents);
    for (const LogModel::View view :
         {LogModel::View::Hex, LogModel::View::Binary, LogModel::View::Text}) {
        m_logMode->addItem(QString(), static_cast<int>(view));
    }
    connect(m_logMode, &QComboBox::activated, this, [this] {
        m_log->setView(static_cast<LogModel::View>(m_logMode->currentData().toInt()));
    });
    m_logHint = new ElidedLabel;
    m_logHint->setProperty("muted", true);
    m_logLatest = new QPushButton;
    connect(m_logLatest, &QPushButton::clicked, m_logView, &QTableView::scrollToBottom);

    auto* const page = new QWidget;
    auto* const row = new QHBoxLayout;
    row->addWidget(m_logMode);
    row->addWidget(m_logHint);
    row->addStretch(1);
    row->addWidget(m_logLatest);
    auto* const layout = new QVBoxLayout(page);
    layout->setContentsMargins(8, 8, 8, 8);
    layout->addLayout(row);
    layout->addWidget(m_logView, 1);
    return page;
}

void MainWindow::buildLayout() {
    m_valuesView = makeTable(m_values, QStringLiteral("valuesView"));
    m_valuesView->setSelectionMode(QAbstractItemView::SingleSelection);
    m_valuesView->verticalHeader()->setDefaultSectionSize(m_valuesView->fontMetrics().height() +
                                                          14);
    m_valuesView->horizontalHeader()->setStretchLastSection(false);
    m_valuesView->horizontalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
    m_valuesView->horizontalHeader()->setSectionResizeMode(ValuesModel::Name, QHeaderView::Stretch);
    m_valuesView->setMinimumWidth(220);

    m_center = new QStackedWidget;
    m_center->addWidget(buildWelcomePage());
    m_center->addWidget(buildGraphPage());

    m_columns = new QSplitter(Qt::Horizontal);
    m_columns->addWidget(m_valuesView);
    m_columns->addWidget(m_center);
    m_columns->setStretchFactor(0, 0);
    m_columns->setStretchFactor(1, 1);
    m_columns->setSizes({400, 780});
    m_columns->setChildrenCollapsible(false);
    connect(m_columns, &QSplitter::splitterMoved, this, [this] { fitValueColumns(true); });

    m_eventsView = makeTable(m_events, QStringLiteral("eventsView"));
    m_sessions = new SessionsPage(recordingsFile());
    connect(m_sessions, &SessionsPage::playRequested, this,
            [this](const SessionInfo& session, double speed) {
                if (mayEndRecording()) {
                    play(session, speed);
                }
            });
    m_send = new SendPage(m_settings);
    connect(m_send, &SendPage::sendRequested, this,
            [this](const Command& command) { m_engine.send(command); });
    m_web = new WebPageTab(m_current, m_settings);
    m_tabs = new QTabWidget;
    m_tabs->setDocumentMode(true);
    m_tabs->tabBar()->setDrawBase(false);
    QWidget* const logPage = buildLogPage();
    logPage->setObjectName(QStringLiteral("log"));
    m_eventsView->setObjectName(QStringLiteral("events"));
    m_send->setObjectName(QStringLiteral("send"));
    m_sessions->setObjectName(QStringLiteral("sessions"));
    m_web->setObjectName(QStringLiteral("web"));
    m_tabs->addTab(logPage, QString());
    m_tabs->addTab(m_eventsView, QString());
    m_tabs->addTab(m_send, QString());
    m_tabs->addTab(m_sessions, QString());
    m_tabs->addTab(m_web, QString());

    m_rows = new QSplitter(Qt::Vertical);
    m_rows->addWidget(m_columns);
    m_rows->addWidget(m_tabs);
    m_rows->setStretchFactor(0, 3);
    m_rows->setStretchFactor(1, 1);
    m_rows->setSizes({470, 210});
    m_rows->setChildrenCollapsible(false);
    setCentralWidget(m_rows);
}

// --- Language and theme ---

void MainWindow::setTexts() {
    m_sessionMenu->setTitle(tr("&Session"));
    m_viewMenu->setTitle(tr("&View"));
    m_themeMenu->setTitle(tr("Theme"));
    m_languageMenu->setTitle(tr("Language"));
    m_helpMenu->setTitle(tr("&Help"));
    m_demoAction->setText(tr("Start demo"));
    m_connectAction->setText(tr("Connect…"));
    m_stopAction->setText(tr("Stop"));
    m_recordAction->setText(tr("Record"));
    m_quitAction->setText(tr("Quit"));
    m_aboutAction->setText(tr("About DeviceScope"));
    m_aboutQtAction->setText(tr("About Qt"));
    const QList<QAction*> themes = m_themes->actions();
    themes[0]->setText(tr("As in the system"));
    themes[1]->setText(tr("Light"));
    themes[2]->setText(tr("Dark"));

    m_demoButton->setText(tr("Start demo"));
    m_connectButton->setText(tr("Connect…"));
    m_stopButton->setText(tr("Stop"));
    m_welcomeTitle->setText(tr("No data yet"));
    m_welcomeText->setText(tr("Start the demo to see a simulated weather station, or connect to a "
                              "real device over a serial port, TCP or UDP."));
    m_welcomeDemo->setText(tr("Start demo"));
    m_welcomeConnect->setText(tr("Connect…"));

    m_span->setAccessibleName(tr("Visible time"));
    for (int i = 0; i < m_span->count(); ++i) {
        const int seconds = m_span->itemData(i).toInt();
        m_span->setItemText(i, seconds < 60     ? tr("%n second(s)", nullptr, seconds)
                               : seconds < 3600 ? tr("%n minute(s)", nullptr, seconds / 60)
                                                : tr("1 hour"));
    }
    showGraphHint();
    m_logMode->setAccessibleName(tr("Show data as"));
    m_logMode->setItemText(0, tr("Hex"));
    m_logMode->setItemText(1, tr("Binary"));
    m_logMode->setItemText(2, tr("Text"));
    m_logLatest->setText(tr("Go to the latest"));
    m_logHint->setFullText(tr("The log stands still while you look at older rows."));
    m_tabs->setTabText(0, tr("Raw log"));
    m_tabs->setTabText(1, tr("Events"));
    m_tabs->setTabText(2, tr("Commands"));
    m_tabs->setTabText(3, tr("Recordings"));
    m_tabs->setTabText(4, tr("Web view"));
    m_valuesView->setAccessibleName(tr("Current values"));
    m_graph->setAccessibleName(tr("Graph"));
    for (QAction* const action : findChildren<QAction*>(QStringLiteral("copyRows"))) {
        action->setText(tr("Copy the rows"));
    }
    updateGraphControls();
    updateButtons();
}

void MainWindow::setLanguage(const QString& code) {
    const bool uk = code == QLatin1String("uk");
    setUkrainian(uk);
    QCoreApplication::removeTranslator(&m_translator);
    QCoreApplication::removeTranslator(&m_qtTranslator);
    // English has a file too: it holds the plural forms.
    if (m_translator.load(QStringLiteral(":/i18n/devicescope_") +
                          (uk ? QStringLiteral("uk") : QStringLiteral("en")))) {
        QCoreApplication::installTranslator(&m_translator);
    }
    if (uk && (m_qtTranslator.load(QStringLiteral("qt_uk"), // its name in the Windows package
                                   QCoreApplication::applicationDirPath() +
                                       QStringLiteral("/translations")) ||
               m_qtTranslator.load(QStringLiteral("qtbase_uk"),
                                   QLibraryInfo::path(QLibraryInfo::TranslationsPath)))) {
        QCoreApplication::installTranslator(&m_qtTranslator);
    }
    for (QAction* const action : m_languages->actions()) {
        action->setChecked(action->data().toString() == code);
    }
    m_settings.setValue(QStringLiteral("language"), code);
}

void MainWindow::setTheme(ThemeChoice choice) {
    m_theme = choice;
    applyTheme(*qApp, choice);
    for (QAction* const action : m_themes->actions()) {
        action->setChecked(action->data().toInt() == static_cast<int>(choice));
    }
    m_settings.setValue(QStringLiteral("theme"), static_cast<int>(choice));
}

void MainWindow::changeEvent(QEvent* event) {
    // The menus are the first thing that is built; before them there is nothing to translate.
    if (event->type() == QEvent::LanguageChange && m_recordingText != nullptr) {
        setTexts();
        refreshSlow();
        for (const QTableView* const view : {m_valuesView, m_logView, m_eventsView}) {
            view->viewport()->update();
            view->horizontalHeader()->reset();
        }
        fitValueColumns(true);
    }
    QMainWindow::changeEvent(event);
}

void MainWindow::showPage(const QString& name) {
    for (int i = 0; i < m_tabs->count(); ++i) {
        if (m_tabs->widget(i)->objectName() == name) {
            m_tabs->setCurrentIndex(i);
        }
    }
}

void MainWindow::startWebView(int port) {
    m_web->startLocal(port);
}

// --- Sessions ---

void MainWindow::startDemo() {
    if (builtInFormats().empty()) {
        return;
    }
    ConnectionChoice choice;
    choice.format = builtInFormats().front().format;
    SimulatorSettings simulator;
    simulator.device.packetsPerSecond = 20;
    simulator.device.leaveLimits = true;
    // A little dirt on the line, so that there is something to see in the counters.
    simulator.device.faults = {.noise = 0.01, .cut = 0.005, .badChecksum = 0.005};
    choice.source = simulator;
    start(choice);
}

void MainWindow::askDemo() {
    if (mayEndRecording()) {
        startDemo();
    }
}

bool MainWindow::recordingNow() const {
    const std::optional<RecorderStatus> recording = m_engine.recording();
    return recording && (recording->state == RecorderStatus::State::Starting ||
                         recording->state == RecorderStatus::State::Recording);
}

/// A new session, a replay or closing the window ends the recording, and nobody should lose the
/// rest of a night to one key or a double click.
bool MainWindow::mayEndRecording() {
    if (!recordingNow()) {
        return true;
    }
    QMessageBox box(QMessageBox::Question, tr("A recording is running"),
                    tr("A recording is running, and this will end it. What is recorded so far "
                       "is saved."),
                    QMessageBox::NoButton, this);
    const QPushButton* const end = box.addButton(tr("End the recording"), QMessageBox::AcceptRole);
    QPushButton* const keep = box.addButton(tr("Keep recording"), QMessageBox::RejectRole);
    box.setDefaultButton(keep);
    box.setEscapeButton(keep);
    box.exec();
    return box.clickedButton() == end;
}

void MainWindow::askConnection() {
    if (!mayEndRecording()) {
        return;
    }
    ConnectionDialog dialog(m_settings, this);
    if (dialog.exec() == QDialog::Accepted) {
        start(dialog.choice());
    }
}

void MainWindow::start(const ConnectionChoice& choice) {
    m_engine.start(choice.source, choice.format, choice.policy);
    sessionStarted(false);
}

void MainWindow::play(const SessionInfo& session, double speed) {
    FormatResult format = parsePacketFormat(session.formatJson.toStdString());
    if (const auto* const error = std::get_if<FormatError>(&format)) {
        QMessageBox box(QMessageBox::Warning, tr("Replay"), translated(*error), QMessageBox::Ok,
                        this);
        box.setTextFormat(Qt::PlainText);
        box.exec();
        return;
    }
    m_engine.start(ReplaySettings{.database = recordingsFile(),
                                  .session = session.id,
                                  .startedMs = session.startedMs,
                                  .speed = speed},
                   std::get<PacketFormat>(format), {});
    sessionStarted(true);
}

void MainWindow::sessionStarted(bool replay) {
    m_replay = replay;
    m_store = m_engine.store();
    m_current->set(m_store);
    m_log->setStore(m_store);
    m_events->setStore(m_store);
    m_graph->setStore(m_store);
    m_values->setStore(m_store); // tells the graph which fields to draw
    m_center->setCurrentIndex(1);
    m_graph->setFocus();
    fitValueColumns(true);
    refreshSlow();
}

void MainWindow::stop() {
    m_engine.stop();
    refreshSlow();
}

void MainWindow::setRecording(bool on) {
    if (on && !m_replay) {
        m_engine.startRecording(recordingsFile());
        m_recordingEndShown = false;
    } else {
        m_engine.stopRecording();
    }
    refreshSlow();
}

void MainWindow::closeEvent(QCloseEvent* event) {
    // The question must not hold up a computer that is shutting down.
    if (!qApp->isSavingSession() && !mayEndRecording()) {
        event->ignore();
        return;
    }
    m_settings.setValue(QStringLiteral("geometry"), saveGeometry());
    m_settings.setValue(QStringLiteral("columns"), m_columns->saveState());
    m_settings.setValue(QStringLiteral("rows"), m_rows->saveState());
    m_engine.stop();
    QMainWindow::closeEvent(event);
}

// --- Refreshing ---

void MainWindow::refreshFast() {
    if (m_engine.running() && m_graph->isVisible() && m_graph->following()) {
        m_graph->update();
    }
}

void MainWindow::refreshSlow() {
    const LiveStatus status = m_store ? m_store->status() : LiveStatus{};
    showStatus(status);
    showCounters(status);
    showRecording();
    m_values->refresh(status);
    fitValueColumns(false);
    // While older rows are on the screen, the log stands still.
    const bool latest = atEnd(m_logView);
    if (latest) {
        m_log->refresh();
        m_logView->scrollToBottom();
    }
    m_logHint->setVisible(!latest);
    m_logLatest->setVisible(!latest);
    const bool eventsLatest = atEnd(m_eventsView);
    m_events->refresh();
    if (eventsLatest) {
        m_eventsView->scrollToBottom();
    }
    const bool connected =
        status.state == LinkState::Connected || status.state == LinkState::Silent;
    m_send->refresh(m_store.get(), connected && !m_replay);
    m_web->refresh();
    showGraphHint();
    updateButtons();
}

void MainWindow::showStatus(const LiveStatus& status) {
    const Theme& theme = Theme::current();
    QColor color = theme.muted;
    if (status.state == LinkState::Connected) {
        color = theme.good;
    } else if (status.state != LinkState::Stopped && status.state != LinkState::Ended) {
        color = theme.warning;
    }
    m_stateMark->setStyleSheet(
        QStringLiteral("background: %1; border-radius: 6px;").arg(color.name()));
    m_state->setText(m_replay && status.state == LinkState::Connected ? tr("Replay")
                                                                      : stateText(status.state));

    QStringList parts;
    if (m_store && status.state != LinkState::Stopped) {
        const PacketFormat& format = m_store->format();
        for (std::size_t i = 0; i < status.fields.size(); ++i) {
            if (status.fields[i].limit != LimitState::Normal) {
                const Field& field = format.fields[i];
                parts += (status.fields[i].limit == LimitState::Above ? tr("%1 is above the limit")
                                                                      : tr("%1 is below the limit"))
                             .arg(fieldLabel(field));
            }
        }
        if (parts.isEmpty() && status.state == LinkState::Connected) {
            parts += formatName(format);
        }
    }
    const bool alarm = !parts.isEmpty() && m_store &&
                       std::ranges::any_of(status.fields, [](const FieldState& field) {
                           return field.limit != LimitState::Normal;
                       });
    if (!status.detail.empty()) {
        parts.prepend(translated(status.detail));
    }
    if (status.state == LinkState::Waiting) {
        const double seconds = static_cast<double>(status.untilRetry.count()) / 1000;
        parts.insert(1, tr("next attempt in %1 s").arg(seconds, 0, 'f', 1));
    }
    m_detail->setFullText(parts.join(QStringLiteral(" · ")));
    if (m_detail->property("error").toBool() != alarm) {
        m_detail->setProperty("error", alarm);
        m_detail->setProperty("muted", !alarm);
        m_detail->style()->polish(m_detail);
    }
}

void MainWindow::showCounters(const LiveStatus& status) {
    if (!m_store) {
        m_counters->clear();
        return;
    }
    const QLocale locale(ukrainian() ? QLocale::Ukrainian : QLocale::English);
    const auto number = [&locale](std::uint64_t value) {
        return locale.toString(static_cast<qulonglong>(value));
    };
    const Counters& counters = status.counters;
    m_counters->setText(
        tr("Good %1 · Broken %2 · Lost %3")
            .arg(number(counters.good), number(counters.broken),
                 m_store->format().sequenceIndex() ? number(counters.lost) : QStringLiteral("—")) +
        QStringLiteral(" · ") +
        tr("%1 packets/s").arg(locale.toString(status.packetsPerSecond, 'f', 0)) +
        QStringLiteral(" · ") + tr("%1/s").arg(sizeText(status.bytesPerSecond)));
    m_counters->setToolTip(tr("Lost packets are counted by the packet number.\nBytes outside of "
                              "packets: %1. Restarts of the packet number: %2.")
                               .arg(number(counters.looseBytes), number(counters.jumps)));
}

void MainWindow::showRecording() {
    const std::optional<RecorderStatus> recording = m_engine.recording();
    if (!recording) {
        return;
    }
    using State = RecorderStatus::State;
    const bool active = recordingNow();
    QString text;
    if (active) {
        text = QStringLiteral("● ") + tr("Recording %1, %2")
                                          .arg(durationText(recording->length),
                                               sizeText(static_cast<double>(recording->bytes)));
    } else if (recording->state == State::Failed) {
        text = tr("The recording stopped: %1").arg(recording->error);
    } else {
        text = tr("Recorded %1, %2")
                   .arg(durationText(recording->length),
                        sizeText(static_cast<double>(recording->bytes)));
    }
    if (recording->dropped > 0) {
        text += QStringLiteral(". ") + tr("The disk is too slow, %1 not recorded")
                                           .arg(sizeText(static_cast<double>(recording->dropped)));
    }
    m_recordingText->setFullText(text);
    const bool alarm = active || recording->state == State::Failed || recording->dropped > 0;
    if (m_recordingText->property("error").toBool() != alarm) {
        m_recordingText->setProperty("error", alarm);
        m_recordingText->style()->polish(m_recordingText);
    }
    if (active && recording->session > 0 && recording->session != m_listedRecording) {
        m_listedRecording = recording->session;
        m_sessions->reload(m_listedRecording);
    }
    if (!active && !m_recordingEndShown) {
        m_recordingEndShown = true;
        m_listedRecording = 0;
        m_sessions->reload(0);
    }
}

void MainWindow::updateButtons() {
    const bool running = m_engine.running();
    const bool active = recordingNow();
    m_stopButton->setEnabled(running);
    m_stopAction->setEnabled(running);
    const bool canRecord = running && !m_replay;
    m_recordButton->setEnabled(canRecord);
    m_recordAction->setEnabled(canRecord);
    m_recordButton->setChecked(active);
    m_recordAction->setChecked(active);
    m_recordButton->setText(active ? tr("Stop recording") : tr("Record"));
}

/// When the table is narrow, the names and the values stay whole and the less important columns go.
/// While numbers change, columns only disappear: a column that comes and goes would be worse.
void MainWindow::fitValueColumns(bool mayShow) {
    const std::array extra{ValuesModel::Lowest, ValuesModel::Highest};
    if (mayShow) {
        for (const int column : extra) {
            m_valuesView->setColumnHidden(column, false);
        }
    }
    const QAbstractItemView* const view = m_valuesView; // sizeHintForColumn() is public only there
    int wanted = 0;
    for (int column = 0; column < ValuesModel::ColumnCount; ++column) {
        if (!m_valuesView->isColumnHidden(column)) {
            wanted += std::max(view->sizeHintForColumn(column),
                               m_valuesView->horizontalHeader()->sectionSizeHint(column));
        }
    }
    if (wanted > m_valuesView->viewport()->width()) {
        for (const int column : extra) {
            m_valuesView->setColumnHidden(column, true);
        }
    }
}

void MainWindow::resizeEvent(QResizeEvent* event) {
    QMainWindow::resizeEvent(event);
    fitValueColumns(true);
}

void MainWindow::showGraphHint() {
    const int hidden = m_graph->hiddenGraphs(); // nobody should look for a chosen field in vain
    m_graphHint->setFullText(hidden > 0
                                 ? tr("%n more graph(s): make the window taller", nullptr, hidden)
                                 : tr("Wheel: zoom. Drag: move. Double click: back to now."));
}

void MainWindow::updateGraphControls() {
    m_pause->setChecked(!m_graph->following());
    m_pause->setText(m_graph->following() ? tr("Pause") : tr("Continue"));
    const auto seconds = std::chrono::duration<double>(m_graph->span()).count();
    int index = -1;
    for (int i = 0; i < m_span->count(); ++i) {
        index = m_span->itemData(i).toInt() == seconds ? i : index;
    }
    m_span->setCurrentIndex(index);
    m_span->setPlaceholderText(tr("%1 s").arg(seconds, 0, 'g', 3));
}

void MainWindow::showAbout() {
    QMessageBox::about(
        this, tr("About DeviceScope"),
        tr("<h3>DeviceScope %1</h3><p>Shows, records and exports live data from a device.</p>"
           "<p>© 2026 Kyrylo Buchynskyi, MIT licence.</p>"
           "<p>Uses Qt %2 under the LGPL 3, SQLite (public domain), nlohmann/json, cpp-httplib "
           "(MIT), libxlsxwriter (BSD) and zlib. The licence texts are in the folder "
           "<i>licenses</i> next to the program.</p>")
            .arg(QCoreApplication::applicationVersion(), QString::fromLatin1(qVersion())));
}

} // namespace ds
