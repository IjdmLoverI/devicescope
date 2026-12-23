#include "gui/sessions_page.h"

#include "gui/text.h"

#include <QApplication>
#include <QBoxLayout>
#include <QComboBox>
#include <QDateTime>
#include <QDir>
#include <QEvent>
#include <QFileDialog>
#include <QFileInfo>
#include <QHeaderView>
#include <QLabel>
#include <QMessageBox>
#include <QPointer>
#include <QProgressBar>
#include <QPushButton>
#include <QStandardPaths>
#include <QStyle>
#include <QTableView>
#include <QThreadPool>

namespace ds {

namespace {

/// Runs `work` in another thread and gives its result to `done` in this one, unless `owner` is
/// gone by then.
template <typename Work, typename Done> void inBackground(QObject* owner, Work work, Done done) {
    QThreadPool::globalInstance()->start(
        [owner = QPointer<QObject>(owner), work = std::move(work), done = std::move(done)] {
            auto result = work();
            QMetaObject::invokeMethod(
                qApp,
                [owner, done, result = std::move(result)] {
                    if (owner) {
                        done(result);
                    }
                },
                Qt::QueuedConnection);
        });
}

} // namespace

SessionsPage::SessionsPage(QString database, QWidget* parent)
    : QWidget(parent), m_database(std::move(database)), m_model(new SessionsModel(this)),
      m_table(new QTableView), m_play(new QPushButton), m_speed(new QComboBox),
      m_export(new QPushButton), m_cancel(new QPushButton), m_progress(new QProgressBar),
      m_message(new ElidedLabel) {
    m_table->setModel(m_model);
    setUpTable(*m_table);
    m_table->setSelectionMode(QAbstractItemView::SingleSelection);
    m_table->horizontalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);

    for (const double speed : {0.5, 1.0, 2.0, 5.0, 10.0, 0.0}) {
        m_speed->addItem(QString(), speed);
    }
    m_speed->setSizeAdjustPolicy(QComboBox::AdjustToContents);
    m_speed->setCurrentIndex(1);
    m_progress->setRange(0, 100);
    m_progress->setMaximumWidth(160);
    m_message->setProperty("muted", true);

    auto* const buttons = new QHBoxLayout;
    buttons->addWidget(m_play);
    buttons->addWidget(m_speed);
    buttons->addSpacing(12);
    buttons->addWidget(m_export);
    buttons->addWidget(m_progress);
    buttons->addWidget(m_cancel);
    buttons->addWidget(m_message, 1);
    auto* const layout = new QVBoxLayout(this);
    layout->setContentsMargins(8, 8, 8, 8);
    layout->addLayout(buttons);
    layout->addWidget(m_table, 1);

    connect(m_table->selectionModel(), &QItemSelectionModel::selectionChanged, this,
            &SessionsPage::updateButtons);
    connect(m_play, &QPushButton::clicked, this, [this] {
        if (const SessionInfo* const session = chosen()) {
            emit playRequested(*session, m_speed->currentData().toDouble());
        }
    });
    connect(m_table, &QTableView::doubleClicked, m_play, &QPushButton::click);
    connect(m_export, &QPushButton::clicked, this, &SessionsPage::askTarget);
    connect(m_cancel, &QPushButton::clicked, this, [this] {
        if (m_stopExport) {
            *m_stopExport = true;
        }
    });
    setTexts();
    updateButtons();
}

SessionsPage::~SessionsPage() {
    if (m_stopExport) {
        *m_stopExport = true;
    }
}

const SessionInfo* SessionsPage::chosen() const {
    const QModelIndexList rows = m_table->selectionModel()->selectedRows();
    return rows.isEmpty() ? nullptr : m_model->at(rows.first().row());
}

void SessionsPage::setTexts() {
    m_play->setText(tr("Play"));
    m_export->setText(tr("Export…"));
    m_cancel->setText(tr("Cancel"));
    m_speed->setAccessibleName(tr("Replay speed"));
    for (int i = 0; i < m_speed->count(); ++i) {
        const double speed = m_speed->itemData(i).toDouble();
        m_speed->setItemText(i,
                             speed == 0 ? tr("As fast as possible") : tr("Speed ×%1").arg(speed));
    }
}

void SessionsPage::changeEvent(QEvent* event) {
    if (event->type() == QEvent::LanguageChange) {
        setTexts();
    }
    QWidget::changeEvent(event);
}

void SessionsPage::updateButtons() {
    const SessionInfo* const session = chosen();
    // Playing the session that is being recorded would end it.
    const bool finished = session != nullptr && !m_model->isActive(*session);
    m_play->setEnabled(finished);
    m_export->setEnabled(finished && !exporting());
    m_export->setVisible(!exporting());
    m_progress->setVisible(exporting());
    m_cancel->setVisible(exporting());
}

void SessionsPage::reload(qint64 active) {
    struct List {
        std::vector<SessionInfo> sessions;
        QString error;
    };
    inBackground(
        this,
        [file = m_database] {
            List list;
            if (QFile::exists(file)) {
                Database database(file);
                auto sessions = database.open() ? database.sessions() : std::nullopt;
                if (sessions) {
                    list.sessions = *std::move(sessions);
                } else {
                    list.error = database.error();
                }
            }
            return list;
        },
        [this, active, number = ++m_reloads](const List& list) {
            if (number != m_reloads) {
                return; // a later reading is on its way
            }
            const SessionInfo* const before = chosen();
            const qint64 id = before != nullptr ? before->id : 0;
            m_model->setSessions(list.sessions, active);
            int row = 0; // the newest one, when the old choice is gone
            for (int i = 0; i < m_model->rowCount(); ++i) {
                row = m_model->at(i)->id == id ? i : row;
            }
            m_table->selectRow(row);
            if (!list.error.isEmpty()) {
                showAboutList(tr("Cannot read the recordings: %1").arg(list.error));
            } else if (list.sessions.empty()) {
                showAboutList(tr("No recordings yet. Press Record during a session."));
            } else {
                showAboutList({});
            }
            updateButtons();
        });
}

void SessionsPage::showAboutList(const QString& text) {
    if (!text.isEmpty() || m_messageIsAboutList) {
        m_message->setFullText(text);
    }
    m_messageIsAboutList = !text.isEmpty();
}

void SessionsPage::askTarget() {
    const SessionInfo* const session = chosen();
    if (session == nullptr) {
        return;
    }
    const QString name = QDateTime::fromMSecsSinceEpoch(session->startedMs)
                             .toString(QStringLiteral("'session' yyyy-MM-dd HH-mm-ss'.xlsx'"));
    const QDir folder(QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation));
    QString filter;
    QString target = QFileDialog::getSaveFileName(
        this, tr("Export the session"), folder.filePath(name),
        tr("Excel workbook (*.xlsx)") + QStringLiteral(";;") + tr("CSV table (*.csv)"), &filter);
    if (target.isEmpty()) {
        return;
    }
    const QString suffix =
        filter.contains(QLatin1String("csv")) ? QStringLiteral(".csv") : QStringLiteral(".xlsx");
    if (!target.endsWith(QLatin1String(".csv"), Qt::CaseInsensitive) &&
        !target.endsWith(QLatin1String(".xlsx"), Qt::CaseInsensitive)) {
        target += suffix;
        // The dialog asked about the name without the suffix.
        if (QFileInfo::exists(target) &&
            QMessageBox::question(
                this, tr("Export the session"),
                tr("%1 already exists. Replace it?").arg(QDir::toNativeSeparators(target))) !=
                QMessageBox::Yes) {
            return;
        }
    }
    exportTo(target);
}

void SessionsPage::exportTo(const QString& target) {
    const SessionInfo* const session = chosen();
    if (session == nullptr || exporting()) {
        return;
    }
    m_stopExport = std::make_shared<std::atomic<bool>>(false);
    m_progress->setValue(0);
    m_message->setFullText({});
    m_messageIsAboutList = false;
    updateButtons();
    const auto progress = [page = QPointer<SessionsPage>(this), stop = m_stopExport,
                           last = -1](double part) mutable {
        const int percent = static_cast<int>(part * 100);
        if (percent != last) {
            last = percent;
            QMetaObject::invokeMethod(
                qApp,
                [page, percent] {
                    if (SessionsPage* const alive = page) {
                        alive->m_progress->setValue(percent);
                    }
                },
                Qt::QueuedConnection);
        }
        return !stop->load();
    };
    inBackground(
        this,
        [file = m_database, id = session->id, target, labels = ukrainian(), progress] {
            return exportSession(file, id, target, labels, progress);
        },
        [this, target](const ExportResult& result) { showResult(result, target); });
}

void SessionsPage::showResult(const ExportResult& result, const QString& target) {
    m_stopExport.reset();
    if (result.ok) {
        m_message->setFullText(
            tr("Saved %n packet(s) to %1", nullptr, static_cast<int>(result.rows))
                .arg(QDir::toNativeSeparators(target)));
    } else if (result.partial) {
        m_message->setFullText(tr("The recording is damaged. Only the first %n packet(s) were "
                                  "saved to %1. Reason: %2",
                                  nullptr, static_cast<int>(result.rows))
                                   .arg(QDir::toNativeSeparators(result.file), result.error));
    } else if (result.cancelled) {
        m_message->setFullText(tr("The export was cancelled"));
    } else {
        m_message->setFullText(tr("The export failed: %1").arg(result.error));
    }
    m_message->setProperty("error", !result.ok && !result.cancelled);
    m_message->style()->polish(m_message);
    updateButtons();
}

} // namespace ds
