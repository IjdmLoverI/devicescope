#include "gui/send_page.h"

#include "gui/elided_label.h"
#include "gui/text.h"
#include "gui/theme.h"

#include <QBoxLayout>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QEvent>
#include <QHeaderView>
#include <QInputDialog>
#include <QLineEdit>
#include <QListWidget>
#include <QPushButton>
#include <QSettings>
#include <QTableView>

#include <algorithm>
#include <utility>

namespace ds {

namespace {

/// The first start has something to try with the simulator.
std::vector<Command> exampleCommands() {
    using std::chrono::milliseconds;
    return {
        {.name = "Ping", .line = "@{id} PING", .replyStart = "@{id} PONG"},
        {.name = "Info", .line = "INFO"},
        {.name = "Rate 50", .line = "RATE 50", .replyStart = "RATE"},
        {.name = "Slow answer",
         .line = "SLOW",
         .replyStart = "SLOW",
         .timeout = milliseconds(1500)},
    };
}

} // namespace

// --- The list of sent commands ---

void CommandsModel::setRecords(std::vector<CommandRecord> records) {
    std::ranges::reverse(records);
    const bool same = records.size() == m_records.size();
    if (!same) {
        beginResetModel();
    }
    m_records = std::move(records);
    if (!same) {
        endResetModel();
    } else if (!m_records.empty()) {
        emit dataChanged(index(0, Result), index(rowCount() - 1, Result));
    }
}

int CommandsModel::rowCount(const QModelIndex& parent) const {
    return parent.isValid() ? 0 : static_cast<int>(m_records.size());
}

int CommandsModel::columnCount(const QModelIndex& parent) const {
    return parent.isValid() ? 0 : ColumnCount;
}

QString CommandsModel::resultText(const CommandRecord& record) {
    QString detail = record.detail.empty() ? QString() : translated(record.detail);
    switch (record.state) {
    case CommandState::Queued:
        return detail.isEmpty() ? tr("in the queue") : detail;
    case CommandState::Sending:
        return tr("sending");
    case CommandState::Waiting:
        return tr("sent, waiting for the answer");
    case CommandState::Replied:
        return tr("%1 (%2 ms)").arg(QString::fromStdString(record.reply)).arg(record.took.count());
    case CommandState::Sent:
        return tr("sent");
    case CommandState::TimedOut:
    case CommandState::Failed:
        return detail;
    }
    return {};
}

QVariant CommandsModel::data(const QModelIndex& index, int role) const {
    if (!index.isValid()) {
        return {};
    }
    const CommandRecord& record = m_records[static_cast<std::size_t>(index.row())];
    if (role == Qt::DisplayRole) {
        switch (index.column()) {
        case Time:
            return clockText(record.wallMs);
        case Name:
            return QString::fromStdString(record.name);
        case Result:
            return resultText(record);
        default:
            return {};
        }
    }
    if (role == Qt::ToolTipRole && index.column() == Result) {
        return resultText(record);
    }
    if (role == Qt::ForegroundRole && index.column() == Result) {
        const Theme& theme = Theme::current();
        switch (record.state) {
        case CommandState::Replied:
        case CommandState::Sent:
            return theme.goodText;
        case CommandState::TimedOut:
        case CommandState::Failed:
            return theme.badText;
        default:
            return theme.muted;
        }
    }
    return {};
}

QVariant CommandsModel::headerData(int section, Qt::Orientation orientation, int role) const {
    if (orientation != Qt::Horizontal) {
        return {};
    }
    if (role == Qt::TextAlignmentRole) {
        return static_cast<int>(Qt::AlignLeft | Qt::AlignVCenter);
    }
    if (role != Qt::DisplayRole) {
        return {};
    }
    switch (section) {
    case Time:
        return tr("Time");
    case Name:
        return tr("Command");
    case Result:
        return tr("Answer");
    default:
        return {};
    }
}

// --- The page ---

SendPage::SendPage(QSettings& settings, QWidget* parent)
    : QWidget(parent), m_settings(settings), m_list(new QListWidget), m_delete(new QPushButton),
      m_savedLabel(new QLabel), m_line(new QLineEdit), m_encoding(new QComboBox),
      m_lineEnd(new QComboBox), m_wait(new QComboBox), m_reply(new QLineEdit),
      m_timeout(new QDoubleSpinBox), m_send(new QPushButton), m_save(new QPushButton),
      m_hint(new ElidedLabel), m_model(new CommandsModel(this)), m_table(new QTableView) {
    m_encoding->addItem(QString(), static_cast<int>(Command::Encoding::Text));
    m_encoding->addItem(QString(), static_cast<int>(Command::Encoding::Hex));
    m_lineEnd->addItem(QStringLiteral("CR LF"), static_cast<int>(Command::LineEnd::CrLf));
    m_lineEnd->addItem(QStringLiteral("LF"), static_cast<int>(Command::LineEnd::Lf));
    m_lineEnd->addItem(QStringLiteral("CR"), static_cast<int>(Command::LineEnd::Cr));
    m_lineEnd->addItem(QString(), static_cast<int>(Command::LineEnd::None));
    m_wait->addItem(QString(), true);
    m_wait->addItem(QString(), false);
    for (QComboBox* const box : {m_encoding, m_lineEnd, m_wait}) {
        box->setSizeAdjustPolicy(QComboBox::AdjustToContents);
    }
    m_line->setMaxLength(1024);
    m_reply->setMaxLength(256);
    m_timeout->setRange(0.1, 60);
    m_timeout->setDecimals(1);
    m_timeout->setValue(1);
    m_send->setProperty("primary", true);
    m_hint->setProperty("muted", true);
    m_savedLabel->setProperty("muted", true);
    m_list->setMinimumWidth(130);
    m_list->setMaximumWidth(220);
    m_list->setFrameShape(QFrame::NoFrame);

    m_table->setModel(m_model);
    m_table->setShowGrid(false);
    m_table->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_table->verticalHeader()->hide();
    m_table->verticalHeader()->setDefaultSectionSize(m_table->fontMetrics().height() + 8);
    m_table->horizontalHeader()->setStretchLastSection(true);
    m_table->horizontalHeader()->setHighlightSections(false);
    m_table->setColumnWidth(CommandsModel::Time,
                            m_table->fontMetrics().horizontalAdvance("00:00:00.000") + 24);
    m_table->setColumnWidth(CommandsModel::Name, 170);

    auto* const saved = new QVBoxLayout;
    saved->addWidget(m_savedLabel);
    saved->addWidget(m_list, 1);
    saved->addWidget(m_delete);
    auto* const first = new QHBoxLayout;
    first->addWidget(m_line, 1);
    first->addWidget(m_encoding);
    first->addWidget(m_lineEnd);
    first->addWidget(m_send);
    auto* const second = new QHBoxLayout;
    second->addWidget(m_wait);
    second->addWidget(m_reply, 1);
    second->addWidget(m_timeout);
    second->addWidget(m_save);
    auto* const right = new QVBoxLayout;
    right->addLayout(first);
    right->addLayout(second);
    right->addWidget(m_hint);
    right->addWidget(m_table, 1);
    auto* const layout = new QHBoxLayout(this);
    layout->setContentsMargins(8, 8, 8, 8);
    layout->addLayout(saved);
    layout->addLayout(right, 1);

    connect(m_send, &QPushButton::clicked, this, &SendPage::send);
    connect(m_line, &QLineEdit::returnPressed, this, &SendPage::send);
    connect(m_line, &QLineEdit::textChanged, this, &SendPage::updateButtons);
    connect(m_save, &QPushButton::clicked, this, &SendPage::saveCommand);
    connect(m_delete, &QPushButton::clicked, this, &SendPage::deleteCommand);
    connect(m_wait, &QComboBox::currentIndexChanged, this, &SendPage::updateButtons);
    connect(m_list, &QListWidget::currentRowChanged, this, [this](int row) {
        if (row >= 0 && std::cmp_less(row, m_saved.size())) {
            toForm(m_saved[static_cast<std::size_t>(row)]);
        }
        updateButtons();
    });
    connect(m_list, &QListWidget::itemDoubleClicked, this, &SendPage::send);
    loadCommands();
    setTexts();
    fillList();
}

void SendPage::setTexts() {
    m_savedLabel->setText(tr("Saved commands"));
    m_delete->setText(tr("Delete"));
    m_line->setPlaceholderText(tr("Line to send"));
    m_line->setAccessibleName(tr("Line to send"));
    m_encoding->setItemText(0, tr("Text"));
    m_encoding->setItemText(1, tr("Hex"));
    m_encoding->setAccessibleName(tr("The line is written as"));
    m_lineEnd->setItemText(3, tr("no line end"));
    m_lineEnd->setAccessibleName(tr("End of the line"));
    m_wait->setItemText(0, tr("wait for an answer"));
    m_wait->setItemText(1, tr("do not wait"));
    m_wait->setAccessibleName(tr("After sending"));
    m_reply->setPlaceholderText(tr("the answer begins with… (empty: any)"));
    m_reply->setAccessibleName(tr("Beginning of the answer"));
    m_timeout->setSuffix(QStringLiteral(" ") + tr("s"));
    m_timeout->setAccessibleName(tr("How long to wait"));
    m_send->setText(tr("Send"));
    m_save->setText(tr("Save…"));
    m_hint->setFullText(tr("{id} is a new number for every command. If the device repeats it, a "
                           "late answer cannot be taken for the next one."));
}

void SendPage::changeEvent(QEvent* event) {
    if (event->type() == QEvent::LanguageChange) {
        setTexts();
    }
    QWidget::changeEvent(event);
}

void SendPage::refresh(const LiveStore* store, bool canSend) {
    m_model->setRecords(store != nullptr ? store->commands() : std::vector<CommandRecord>{});
    if (canSend != m_canSend) {
        m_canSend = canSend;
        updateButtons();
    }
}

void SendPage::updateButtons() {
    const bool waits = m_wait->currentData().toBool();
    m_reply->setEnabled(waits);
    m_timeout->setEnabled(waits);
    m_send->setEnabled(m_canSend && !m_line->text().isEmpty());
    m_save->setEnabled(!m_line->text().isEmpty());
    m_delete->setEnabled(m_list->currentRow() >= 0);
}

Command SendPage::fromForm() const {
    Command command;
    command.line = m_line->text().toStdString();
    command.encoding = static_cast<Command::Encoding>(m_encoding->currentData().toInt());
    command.lineEnd = static_cast<Command::LineEnd>(m_lineEnd->currentData().toInt());
    command.wantsReply = m_wait->currentData().toBool();
    command.replyStart = m_reply->text().toStdString();
    command.timeout =
        std::chrono::milliseconds(static_cast<qint64>(std::round(m_timeout->value() * 1000)));
    // The name of the saved command, as long as the line is still the same.
    if (const int row = m_list->currentRow(); row >= 0) {
        const Command& saved = m_saved[static_cast<std::size_t>(row)];
        command.name = saved.line == command.line ? saved.name : std::string();
    }
    return command;
}

void SendPage::toForm(const Command& command) {
    m_line->setText(QString::fromStdString(command.line));
    m_encoding->setCurrentIndex(m_encoding->findData(static_cast<int>(command.encoding)));
    m_lineEnd->setCurrentIndex(m_lineEnd->findData(static_cast<int>(command.lineEnd)));
    m_wait->setCurrentIndex(command.wantsReply ? 0 : 1);
    m_reply->setText(QString::fromStdString(command.replyStart));
    m_timeout->setValue(static_cast<double>(command.timeout.count()) / 1000);
}

void SendPage::send() {
    if (m_send->isEnabled()) {
        emit sendRequested(fromForm());
    }
}

void SendPage::saveCommand() {
    Command command = fromForm();
    bool ok = false;
    const QString name =
        QInputDialog::getText(
            this, tr("Save the command"), tr("Name"), QLineEdit::Normal,
            QString::fromStdString(command.name.empty() ? command.line : command.name), &ok)
            .trimmed();
    if (!ok || name.isEmpty()) {
        return;
    }
    command.name = name.toStdString();
    const auto old = std::ranges::find(m_saved, command.name, &Command::name);
    if (old != m_saved.end()) {
        *old = command;
    } else {
        m_saved.push_back(command);
    }
    storeCommands();
    fillList();
}

void SendPage::deleteCommand() {
    if (const int row = m_list->currentRow(); row >= 0) {
        m_saved.erase(m_saved.begin() + row);
        storeCommands();
        fillList();
    }
}

void SendPage::fillList() {
    const QSignalBlocker blocker(m_list);
    m_list->clear();
    for (const Command& command : m_saved) {
        auto* const item = new QListWidgetItem(QString::fromStdString(command.name), m_list);
        item->setToolTip(QString::fromStdString(command.line));
    }
    updateButtons();
}

void SendPage::loadCommands() {
    const int count = m_settings.beginReadArray(QStringLiteral("commands"));
    for (int i = 0; i < count; ++i) {
        m_settings.setArrayIndex(i);
        const auto value = [this](const char* key) { return m_settings.value(QLatin1String(key)); };
        m_saved.push_back(
            {.name = value("name").toString().toStdString(),
             .line = value("line").toString().toStdString(),
             .encoding = value("hex").toBool() ? Command::Encoding::Hex : Command::Encoding::Text,
             .lineEnd = static_cast<Command::LineEnd>(std::clamp(value("lineEnd").toInt(), 0, 3)),
             .wantsReply = value("wantsReply").toBool(),
             .replyStart = value("replyStart").toString().toStdString(),
             .timeout = std::chrono::milliseconds(value("timeout").toLongLong())});
    }
    m_settings.endArray();
    if (!m_settings.contains(QStringLiteral("commands/size"))) {
        m_saved = exampleCommands();
    }
}

void SendPage::storeCommands() {
    m_settings.remove(QStringLiteral("commands"));
    m_settings.beginWriteArray(QStringLiteral("commands"), static_cast<int>(m_saved.size()));
    for (std::size_t i = 0; i < m_saved.size(); ++i) {
        const Command& command = m_saved[i];
        m_settings.setArrayIndex(static_cast<int>(i));
        m_settings.setValue(QStringLiteral("name"), QString::fromStdString(command.name));
        m_settings.setValue(QStringLiteral("line"), QString::fromStdString(command.line));
        m_settings.setValue(QStringLiteral("hex"), command.encoding == Command::Encoding::Hex);
        m_settings.setValue(QStringLiteral("lineEnd"), static_cast<int>(command.lineEnd));
        m_settings.setValue(QStringLiteral("wantsReply"), command.wantsReply);
        m_settings.setValue(QStringLiteral("replyStart"),
                            QString::fromStdString(command.replyStart));
        m_settings.setValue(QStringLiteral("timeout"), qint64{command.timeout.count()});
    }
    m_settings.endArray();
    m_settings.setValue(QStringLiteral("commands/size"), static_cast<int>(m_saved.size()));
}

} // namespace ds
