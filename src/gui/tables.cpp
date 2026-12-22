#include "gui/tables.h"

#include "gui/text.h"
#include "gui/theme.h"

#include <QAction>
#include <QClipboard>
#include <QDateTime>
#include <QFontDatabase>
#include <QGuiApplication>
#include <QHeaderView>
#include <QLocale>
#include <QPainter>
#include <QPixmap>
#include <QTableView>

#include <algorithm>
#include <map>

namespace ds {

namespace {

constexpr std::size_t kShownAtStart = 4;

QVariant headerText(int section, Qt::Orientation orientation, int role,
                    std::initializer_list<QString> names) {
    if (orientation != Qt::Horizontal || section < 0 ||
        static_cast<std::size_t>(section) >= names.size()) {
        return {};
    }
    if (role == Qt::DisplayRole) {
        return *(names.begin() + section);
    }
    if (role == Qt::TextAlignmentRole) {
        return static_cast<int>(Qt::AlignLeft | Qt::AlignVCenter);
    }
    return {};
}

QPixmap colorMark(const QColor& color) {
    QPixmap pixmap(12, 12);
    pixmap.fill(Qt::transparent);
    QPainter painter(&pixmap);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(QPen(color, 3, Qt::SolidLine, Qt::RoundCap));
    painter.drawLine(2, 6, 10, 6);
    return pixmap;
}

QString copiedRows(const QTableView& table) {
    QModelIndexList rows = table.selectionModel()->selectedRows();
    std::ranges::sort(rows, {}, &QModelIndex::row); // they come in the order of the choice
    const QAbstractItemModel* const model = table.model();
    QStringList lines;
    for (const QModelIndex& row : rows) {
        QStringList cells;
        for (int column = 0; column < model->columnCount(); ++column) {
            if (!table.isColumnHidden(column)) {
                cells += model->index(row.row(), column).data().toString();
            }
        }
        lines += cells.join(QLatin1Char('\t'));
    }
    return lines.join(QLatin1Char('\n'));
}

} // namespace

void setUpTable(QTableView& table) {
    table.setShowGrid(false);
    table.setWordWrap(false);
    table.setSelectionBehavior(QAbstractItemView::SelectRows);
    table.setEditTriggers(QAbstractItemView::NoEditTriggers);
    table.setTabKeyNavigation(false);
    table.verticalHeader()->hide();
    table.horizontalHeader()->setHighlightSections(false);
    table.horizontalHeader()->setStretchLastSection(true);
    auto* const copy = new QAction(&table);
    copy->setObjectName(QStringLiteral("copyRows")); // the window sets its text
    copy->setShortcut(QKeySequence::Copy);
    copy->setShortcutContext(Qt::WidgetShortcut);
    QObject::connect(copy, &QAction::triggered, &table, [&table] {
        if (const QString text = copiedRows(table); !text.isEmpty()) {
            QGuiApplication::clipboard()->setText(text);
        }
    });
    table.addAction(copy);
    table.setContextMenuPolicy(Qt::ActionsContextMenu);
}

// --- Values ---

void ValuesModel::setStore(std::shared_ptr<const LiveStore> store) {
    beginResetModel();
    // The same device again: the graph keeps the fields that the user has chosen.
    const bool same =
        m_store && store && m_store->format().sourceText == store->format().sourceText;
    m_store = std::move(store);
    if (!same) {
        m_shown.clear();
    }
    m_states.clear();
    if (m_store) {
        const auto& fields = m_store->format().fields;
        m_states.resize(fields.size());
        for (std::size_t i = 0; !same && i < fields.size() && m_shown.size() < kShownAtStart; ++i) {
            if (fields[i].role == FieldRole::Value) {
                m_shown.insert(i);
            }
        }
    }
    endResetModel();
    for (const std::size_t field : m_shown) {
        emit shownChanged(field, true);
    }
}

void ValuesModel::refresh(const LiveStatus& status) {
    if (m_states.empty() || status.fields.size() != m_states.size()) {
        return;
    }
    m_states = status.fields;
    emit dataChanged(index(0, Value), index(rowCount() - 1, Highest));
}

int ValuesModel::rowCount(const QModelIndex& parent) const {
    return parent.isValid() ? 0 : static_cast<int>(m_states.size());
}

int ValuesModel::columnCount(const QModelIndex& parent) const {
    return parent.isValid() ? 0 : ColumnCount;
}

QString ValuesModel::cellText(std::size_t row, int column) const {
    const Field& field = m_store->format().fields[row];
    const FieldState& state = m_states[row];
    switch (column) {
    case Name:
        return fieldLabel(field);
    case Value:
        if (!state.known) {
            return QStringLiteral("—");
        }
        // The arrow says the same as the colour, for those who do not see the colour.
        return (state.limit == LimitState::Above   ? QStringLiteral("▲ ")
                : state.limit == LimitState::Below ? QStringLiteral("▼ ")
                                                   : QString()) +
               fieldValue(field, state.value) +
               (field.unit.empty() ? QString() : QLatin1Char(' ') + unitText(field));
    case Lowest:
        return state.known ? fieldValue(field, state.lowest) : QString();
    case Highest:
        return state.known ? fieldValue(field, state.highest) : QString();
    default:
        return {};
    }
}

QVariant ValuesModel::data(const QModelIndex& index, int role) const {
    if (!index.isValid() || !m_store) {
        return {};
    }
    const auto row = static_cast<std::size_t>(index.row());
    const Field& field = m_store->format().fields[row];
    const Theme& theme = Theme::current();
    switch (role) {
    case Qt::DisplayRole:
        return cellText(row, index.column());
    case Qt::CheckStateRole:
        if (index.column() == Name) {
            return m_shown.contains(row) ? Qt::Checked : Qt::Unchecked;
        }
        return {};
    case Qt::DecorationRole:
        if (index.column() == Name) { // an empty mark keeps the names in one column
            return colorMark(m_shown.contains(row) ? theme.line(row) : QColor(Qt::transparent));
        }
        return {};
    case Qt::TextAlignmentRole:
        return static_cast<int>((index.column() == Name ? Qt::AlignLeft : Qt::AlignRight) |
                                Qt::AlignVCenter);
    case Qt::ForegroundRole:
        if (index.column() == Value && m_states[row].limit != LimitState::Normal) {
            return theme.badText;
        }
        return index.column() >= Lowest ? QVariant(theme.muted) : QVariant();
    case Qt::FontRole:
        if (index.column() == Value) {
            QFont font;
            font.setWeight(QFont::DemiBold);
            return font;
        }
        return {};
    case Qt::ToolTipRole:
        if (field.min || field.max) {
            return tr("Normal range: %1 … %2")
                .arg(field.min ? fieldValue(field, *field.min) : QStringLiteral("−∞"),
                     field.max ? fieldValue(field, *field.max) : QStringLiteral("∞"));
        }
        return toolTipText(fieldLabel(field));
    default:
        return {};
    }
}

bool ValuesModel::setData(const QModelIndex& index, const QVariant& value, int role) {
    if (role != Qt::CheckStateRole || index.column() != Name) {
        return false;
    }
    const auto field = static_cast<std::size_t>(index.row());
    const bool shown = value.toInt() == Qt::Checked;
    if (shown) {
        m_shown.insert(field);
    } else {
        m_shown.erase(field);
    }
    emit dataChanged(index, index);
    emit shownChanged(field, shown);
    return true;
}

QVariant ValuesModel::headerData(int section, Qt::Orientation orientation, int role) const {
    if (role == Qt::TextAlignmentRole && orientation == Qt::Horizontal && section != Name) {
        return static_cast<int>(Qt::AlignRight | Qt::AlignVCenter);
    }
    return headerText(section, orientation, role,
                      {tr("Field"), tr("Value"), tr("Lowest"), tr("Highest")});
}

Qt::ItemFlags ValuesModel::flags(const QModelIndex& index) const {
    const Qt::ItemFlags flags = QAbstractTableModel::flags(index);
    return index.column() == Name ? flags | Qt::ItemIsUserCheckable : flags;
}

// --- Log ---

void LogModel::setStore(std::shared_ptr<const LiveStore> store) {
    beginResetModel();
    m_store = std::move(store);
    m_rows.clear();
    m_last = 0;
    endResetModel();
}

void LogModel::setView(View view) {
    m_view = view;
    if (!m_rows.empty()) {
        emit dataChanged(index(0, Data), index(rowCount() - 1, Data));
    }
}

void LogModel::refresh() {
    if (!m_store) {
        return;
    }
    std::vector<NumberedLogEntry> fresh = m_store->logAfter(m_last, kRowsPerRefresh);
    if (fresh.empty()) {
        return;
    }
    m_last = fresh.back().number;
    if (m_rows.size() + fresh.size() > kRows) {
        const std::size_t extra = m_rows.size() + fresh.size() - kRows;
        beginRemoveRows({}, 0, static_cast<int>(extra) - 1);
        m_rows.erase(m_rows.begin(), m_rows.begin() + static_cast<std::ptrdiff_t>(extra));
        endRemoveRows();
    }
    const int first = rowCount();
    beginInsertRows({}, first, first + static_cast<int>(fresh.size()) - 1);
    std::ranges::move(fresh, std::back_inserter(m_rows));
    endInsertRows();
}

int LogModel::rowCount(const QModelIndex& parent) const {
    return parent.isValid() ? 0 : static_cast<int>(m_rows.size());
}

int LogModel::columnCount(const QModelIndex& parent) const {
    return parent.isValid() ? 0 : ColumnCount;
}

QString LogModel::bytesText(ByteView bytes) const {
    switch (m_view) {
    case View::Hex:
        return QString::fromStdString(toHex(bytes));
    case View::Binary:
        return QString::fromStdString(toBinary(bytes));
    case View::Text:
        return QString::fromStdString(toPrintable(bytes));
    }
    return {};
}

/// The entry in lines of equal length, because a row of the table may show only its beginning.
QString LogModel::wholeEntry(const LogEntry& entry) const {
    const std::size_t perLine = m_view == View::Hex ? 16 : m_view == View::Binary ? 8 : 64;
    const ByteView bytes = entry.bytes;
    QStringList lines;
    for (std::size_t at = 0; at < bytes.size(); at += perLine) {
        lines += bytesText(bytes.subspan(at, std::min(perLine, bytes.size() - at)));
    }
    if (entry.fullSize > bytes.size()) {
        lines +=
            tr("… and %n more byte(s)", nullptr, static_cast<int>(entry.fullSize - bytes.size()));
    }
    return QStringLiteral("<pre>") + lines.join(QLatin1Char('\n')).toHtmlEscaped() +
           QStringLiteral("</pre>");
}

QString LogModel::rowText(const LogEntry& entry) const {
    const QString text = bytesText(entry.bytes);
    return entry.fullSize > entry.bytes.size() ? text + QStringLiteral(" …") : text;
}

QVariant LogModel::data(const QModelIndex& index, int role) const {
    if (!index.isValid()) {
        return {};
    }
    const NumberedLogEntry& row = m_rows[static_cast<std::size_t>(index.row())];
    const Theme& theme = Theme::current();
    if (role == Qt::DisplayRole) {
        switch (index.column()) {
        case Number:
            return QString::number(row.number);
        case Time:
            return clockText(m_store->wallMsAt(row.entry.at));
        case Kind:
            switch (row.entry.kind) {
            case LogKind::Packet:
                return tr("← packet");
            case LogKind::Broken:
                switch (row.entry.reason) {
                case BrokenReason::Checksum:
                    return tr("← bad checksum");
                case BrokenReason::Length:
                    return tr("← bad length");
                case BrokenReason::Incomplete:
                    return tr("← cut packet");
                }
                return {};
            case LogKind::Loose:
                return tr("← other");
            case LogKind::Sent:
                return tr("→ sent");
            }
            return {};
        case Size:
            return QString::number(row.entry.fullSize);
        case Data:
            return rowText(row.entry);
        default:
            return {};
        }
    }
    if (role == Qt::ToolTipRole && index.column() == Data) {
        return wholeEntry(row.entry);
    }
    if (role == Qt::FontRole && index.column() == Data) {
        static const QFont font = QFontDatabase::systemFont(QFontDatabase::FixedFont);
        return font;
    }
    if (role == Qt::TextAlignmentRole && (index.column() == Number || index.column() == Size)) {
        return static_cast<int>(Qt::AlignRight | Qt::AlignVCenter);
    }
    if (role == Qt::ForegroundRole) {
        if (row.entry.kind == LogKind::Broken) {
            return theme.badText;
        }
        if (row.entry.kind == LogKind::Sent) {
            return theme.accent;
        }
        if (row.entry.kind == LogKind::Loose || index.column() < Data) {
            return theme.muted;
        }
    }
    return {};
}

QVariant LogModel::headerData(int section, Qt::Orientation orientation, int role) const {
    if (role == Qt::TextAlignmentRole && orientation == Qt::Horizontal &&
        (section == Number || section == Size)) {
        return static_cast<int>(Qt::AlignRight | Qt::AlignVCenter);
    }
    return headerText(section, orientation, role,
                      {tr("No."), tr("Time"), tr("Kind"), tr("Bytes"), tr("Data")});
}

// --- Events ---

void EventsModel::setStore(std::shared_ptr<const LiveStore> store) {
    beginResetModel();
    m_store = std::move(store);
    m_rows.clear();
    endResetModel();
}

void EventsModel::refresh() {
    if (!m_store) {
        return;
    }
    const std::uint64_t last = m_rows.empty() ? 0 : m_rows.back().number;
    std::vector<NumberedEvent> fresh = m_store->eventsAfter(last);
    if (fresh.empty()) {
        return;
    }
    if (m_rows.size() + fresh.size() > LiveStore::kEvents) {
        const std::size_t extra = m_rows.size() + fresh.size() - LiveStore::kEvents;
        beginRemoveRows({}, 0, static_cast<int>(extra) - 1);
        m_rows.erase(m_rows.begin(), m_rows.begin() + static_cast<std::ptrdiff_t>(extra));
        endRemoveRows();
    }
    const int first = rowCount();
    beginInsertRows({}, first, first + static_cast<int>(fresh.size()) - 1);
    std::ranges::move(fresh, std::back_inserter(m_rows));
    endInsertRows();
}

int EventsModel::rowCount(const QModelIndex& parent) const {
    return parent.isValid() ? 0 : static_cast<int>(m_rows.size());
}

int EventsModel::columnCount(const QModelIndex& parent) const {
    return parent.isValid() ? 0 : ColumnCount;
}

QVariant EventsModel::data(const QModelIndex& index, int role) const {
    if (!index.isValid()) {
        return {};
    }
    const Event& event = m_rows[static_cast<std::size_t>(index.row())].event;
    if (role == Qt::DisplayRole) {
        return index.column() == Time ? clockText(event.wallMs)
                                      : translated(event.message, &m_store->format());
    }
    if (role == Qt::ToolTipRole && index.column() == Text) {
        return toolTipText(translated(event.message, &m_store->format()));
    }
    if (role == Qt::ForegroundRole) {
        if (event.kind == EventKind::Limit) {
            return Theme::current().badText;
        }
        return index.column() == Time ? QVariant(Theme::current().muted) : QVariant();
    }
    return {};
}

QVariant EventsModel::headerData(int section, Qt::Orientation orientation, int role) const {
    return headerText(section, orientation, role, {tr("Time"), tr("Event")});
}

// --- Sessions ---

void SessionsModel::setSessions(std::vector<SessionInfo> sessions, qint64 active) {
    beginResetModel();
    m_sessions = std::move(sessions);
    m_active = active;
    m_namesUk.clear();
    std::map<QByteArray, QString> known; // most recordings share a few descriptions
    for (const SessionInfo& info : m_sessions) {
        const auto [found, fresh] = known.try_emplace(info.formatJson, info.formatName);
        if (fresh) {
            const FormatResult format = parsePacketFormat(info.formatJson.toStdString());
            if (const auto* const good = std::get_if<PacketFormat>(&format)) {
                found->second = QString::fromStdString(good->nameUk);
            }
        }
        m_namesUk.push_back(found->second);
    }
    endResetModel();
}

const SessionInfo* SessionsModel::at(int row) const {
    return row >= 0 && row < rowCount() ? &m_sessions[static_cast<std::size_t>(row)] : nullptr;
}

int SessionsModel::rowCount(const QModelIndex& parent) const {
    return parent.isValid() ? 0 : static_cast<int>(m_sessions.size());
}

int SessionsModel::columnCount(const QModelIndex& parent) const {
    return parent.isValid() ? 0 : ColumnCount;
}

QVariant SessionsModel::data(const QModelIndex& index, int role) const {
    if (!index.isValid() || role != Qt::DisplayRole) {
        return {};
    }
    const auto row = static_cast<std::size_t>(index.row());
    const SessionInfo& info = m_sessions[row];
    // The list is a picture of one moment, and these two numbers grow all the time.
    const bool grows = !info.closed && isActive(info);
    switch (index.column()) {
    case Started:
        return QDateTime::fromMSecsSinceEpoch(info.startedMs)
            .toString(QStringLiteral("yyyy-MM-dd HH:mm:ss"));
    case Length:
        return grows ? QStringLiteral("—") : durationText(info.length);
    case Size:
        return grows ? QStringLiteral("—") : sizeText(static_cast<double>(info.bytes));
    case Source:
        return sourceText(info.source);
    case Format:
        return ukrainian() ? m_namesUk[row] : info.formatName;
    case State:
        if (info.closed) {
            return tr("complete");
        }
        return isActive(info) ? tr("recording now") : tr("not finished");
    default:
        return {};
    }
}

QVariant SessionsModel::headerData(int section, Qt::Orientation orientation, int role) const {
    return headerText(
        section, orientation, role,
        {tr("Started"), tr("Length"), tr("Size"), tr("Source"), tr("Packet format"), tr("State")});
}

} // namespace ds
