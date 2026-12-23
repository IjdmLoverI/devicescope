#pragma once

#include "engine/engine.h"
#include "gui/connection_dialog.h"
#include "gui/elided_label.h"
#include "gui/tables.h"
#include "gui/theme.h"

#include <QMainWindow>
#include <QSettings>
#include <QTimer>
#include <QTranslator>

class QActionGroup;
class QComboBox;
class QMenu;
class QPushButton;
class QSplitter;
class QStackedWidget;
class QTabWidget;
class QTableView;

namespace ds {

class CurrentStore;
class GraphWidget;
class SendPage;
class SessionsPage;
class WebPageTab;

class MainWindow final : public QMainWindow {
    Q_OBJECT

public:
    /// Settings and recordings live in `dataFolder`.
    explicit MainWindow(const QString& dataFolder, QWidget* parent = nullptr);
    ~MainWindow() override;

    void startDemo();
    void start(const ConnectionChoice& choice);
    void stop();
    void setRecording(bool on);
    void play(const SessionInfo& session, double speed);

    /// "en" or "uk".
    void setLanguage(const QString& code);
    void setTheme(ThemeChoice choice);
    /// Shows one of the lower pages by its object name: log, events, send, sessions, web.
    void showPage(const QString& name);
    /// Turns the web view on, only for this computer.
    void startWebView(int port);

    [[nodiscard]] Engine& engine() { return m_engine; }
    [[nodiscard]] QString recordingsFile() const;

protected:
    void changeEvent(QEvent* event) override;
    void closeEvent(QCloseEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;

private:
    void buildMenus();
    void buildToolBar();
    void buildStatusStrip();
    QWidget* buildGraphPage();
    QWidget* buildWelcomePage();
    QWidget* buildLogPage();
    void buildLayout();
    void setTexts();
    void askDemo();
    void askConnection();
    [[nodiscard]] bool recordingNow() const;
    /// Asks the user when a recording is running. False: it has to go on.
    [[nodiscard]] bool mayEndRecording();
    void sessionStarted(bool replay);
    void refreshFast();
    void refreshSlow();
    void showStatus(const LiveStatus& status);
    void showCounters(const LiveStatus& status);
    void showRecording();
    void updateButtons();
    void updateGraphControls();
    void showGraphHint();
    void fitValueColumns(bool mayShow);
    void showAbout();

    QString m_dataFolder;
    QSettings m_settings;
    QTranslator m_translator;
    QTranslator m_qtTranslator;
    Engine m_engine;
    std::shared_ptr<const LiveStore> m_store;
    /// The same store for the threads of the web server.
    std::shared_ptr<CurrentStore> m_current;
    bool m_replay = false;
    /// The recording whose end was already shown.
    bool m_recordingEndShown = true;
    /// The running recording that is already in the list, or 0.
    qint64 m_listedRecording = 0;
    ThemeChoice m_theme = ThemeChoice::System;

    ValuesModel* m_values;
    LogModel* m_log;
    EventsModel* m_events;

    QMenu* m_sessionMenu = nullptr;
    QMenu* m_viewMenu = nullptr;
    QMenu* m_themeMenu = nullptr;
    QMenu* m_languageMenu = nullptr;
    QMenu* m_helpMenu = nullptr;
    QAction* m_demoAction = nullptr;
    QAction* m_connectAction = nullptr;
    QAction* m_stopAction = nullptr;
    QAction* m_recordAction = nullptr;
    QAction* m_quitAction = nullptr;
    QAction* m_aboutAction = nullptr;
    QAction* m_aboutQtAction = nullptr;
    QActionGroup* m_themes = nullptr;
    QActionGroup* m_languages = nullptr;

    QPushButton* m_demoButton = nullptr;
    QPushButton* m_connectButton = nullptr;
    QPushButton* m_stopButton = nullptr;
    QPushButton* m_recordButton = nullptr;
    QLabel* m_stateMark = nullptr;
    QLabel* m_state = nullptr;
    ElidedLabel* m_detail = nullptr;

    QSplitter* m_columns = nullptr;
    QSplitter* m_rows = nullptr;
    QTableView* m_valuesView = nullptr;
    QStackedWidget* m_center = nullptr;
    GraphWidget* m_graph = nullptr;
    QPushButton* m_pause = nullptr;
    QComboBox* m_span = nullptr;
    ElidedLabel* m_graphHint = nullptr;
    QLabel* m_welcomeTitle = nullptr;
    QLabel* m_welcomeText = nullptr;
    QPushButton* m_welcomeDemo = nullptr;
    QPushButton* m_welcomeConnect = nullptr;

    QTabWidget* m_tabs = nullptr;
    QTableView* m_logView = nullptr;
    QComboBox* m_logMode = nullptr;
    ElidedLabel* m_logHint = nullptr;
    QPushButton* m_logLatest = nullptr;
    QTableView* m_eventsView = nullptr;
    SendPage* m_send = nullptr;
    SessionsPage* m_sessions = nullptr;
    WebPageTab* m_web = nullptr;

    QLabel* m_counters = nullptr;
    ElidedLabel* m_recordingText = nullptr;

    QTimer m_fastTimer;
    QTimer m_slowTimer;
};

} // namespace ds
