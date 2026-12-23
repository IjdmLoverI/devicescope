#pragma once

#include "engine/exporter.h"
#include "gui/elided_label.h"
#include "gui/tables.h"

#include <QWidget>

#include <atomic>

class QComboBox;
class QProgressBar;
class QPushButton;
class QTableView;

namespace ds {

/// The list of recorded sessions with replay and export. Files are read and written in the
/// background, so a slow disk does not stop the window.
class SessionsPage final : public QWidget {
    Q_OBJECT

public:
    explicit SessionsPage(QString database, QWidget* parent = nullptr);
    ~SessionsPage() override;

    /// Reads the list again. `active` is the session that is being recorded now, or 0.
    void reload(qint64 active);
    /// Exports the chosen session; the kind of the file follows from its name.
    void exportTo(const QString& target);
    [[nodiscard]] bool exporting() const { return m_stopExport != nullptr; }

signals:
    void playRequested(const ds::SessionInfo& session, double speed);

protected:
    void changeEvent(QEvent* event) override;

private:
    [[nodiscard]] const SessionInfo* chosen() const;
    void setTexts();
    void updateButtons();
    void askTarget();
    void showResult(const ExportResult& result, const QString& target);
    /// What the list itself has to say, or nothing. The result of an export stays until the next
    /// one.
    void showAboutList(const QString& text);

    QString m_database;
    SessionsModel* m_model;
    QTableView* m_table;
    QPushButton* m_play;
    QComboBox* m_speed;
    QPushButton* m_export;
    QPushButton* m_cancel;
    QProgressBar* m_progress;
    ElidedLabel* m_message;
    int m_reloads = 0;
    bool m_messageIsAboutList = false;
    /// Shared with the background work; true means "stop".
    std::shared_ptr<std::atomic<bool>> m_stopExport;
};

} // namespace ds
