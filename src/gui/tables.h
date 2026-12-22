#pragma once

#include "core/live_store.h"
#include "engine/database.h"

#include <QAbstractTableModel>

#include <deque>
#include <memory>
#include <set>

class QTableView;

namespace ds {

/// What all tables of the window have in common: whole rows, a quiet look, Tab goes on to the next
/// part of the window, and Ctrl+C copies the chosen rows.
void setUpTable(QTableView& table);

/// Current values of all fields. The check box chooses the fields of the graph.
class ValuesModel final : public QAbstractTableModel {
    Q_OBJECT

public:
    enum Column { Name, Value, Lowest, Highest, ColumnCount };

    using QAbstractTableModel::QAbstractTableModel;

    void setStore(std::shared_ptr<const LiveStore> store);
    void refresh(const LiveStatus& status);
    [[nodiscard]] const std::set<std::size_t>& shownFields() const { return m_shown; }

    [[nodiscard]] int rowCount(const QModelIndex& parent = {}) const override;
    [[nodiscard]] int columnCount(const QModelIndex& parent = {}) const override;
    [[nodiscard]] QVariant data(const QModelIndex& index, int role) const override;
    [[nodiscard]] bool setData(const QModelIndex& index, const QVariant& value, int role) override;
    [[nodiscard]] QVariant headerData(int section, Qt::Orientation orientation,
                                      int role) const override;
    [[nodiscard]] Qt::ItemFlags flags(const QModelIndex& index) const override;

signals:
    void shownChanged(std::size_t field, bool shown);

private:
    [[nodiscard]] QString cellText(std::size_t row, int column) const;

    std::shared_ptr<const LiveStore> m_store;
    std::vector<FieldState> m_states;
    std::set<std::size_t> m_shown;
};

/// The raw log. It shows the latest entries; when they come faster than they can be shown, some
/// are skipped, and the numbers in the first column show it.
class LogModel final : public QAbstractTableModel {
    Q_OBJECT

public:
    enum Column { Number, Time, Kind, Size, Data, ColumnCount };
    enum class View { Hex, Binary, Text };
    static constexpr std::size_t kRows = 5'000;
    static constexpr std::size_t kRowsPerRefresh = 500;

    using QAbstractTableModel::QAbstractTableModel;

    void setStore(std::shared_ptr<const LiveStore> store);
    void setView(View view);
    void refresh();

    [[nodiscard]] int rowCount(const QModelIndex& parent = {}) const override;
    [[nodiscard]] int columnCount(const QModelIndex& parent = {}) const override;
    [[nodiscard]] QVariant data(const QModelIndex& index, int role) const override;
    [[nodiscard]] QVariant headerData(int section, Qt::Orientation orientation,
                                      int role) const override;

private:
    [[nodiscard]] QString bytesText(ByteView bytes) const;
    [[nodiscard]] QString rowText(const LogEntry& entry) const;
    [[nodiscard]] QString wholeEntry(const LogEntry& entry) const;

    std::shared_ptr<const LiveStore> m_store;
    std::deque<NumberedLogEntry> m_rows;
    std::uint64_t m_last = 0;
    View m_view = View::Hex;
};

/// Connections, limits, commands: everything that happened, the newest at the end.
class EventsModel final : public QAbstractTableModel {
    Q_OBJECT

public:
    enum Column { Time, Text, ColumnCount };

    using QAbstractTableModel::QAbstractTableModel;

    void setStore(std::shared_ptr<const LiveStore> store);
    void refresh();

    [[nodiscard]] int rowCount(const QModelIndex& parent = {}) const override;
    [[nodiscard]] int columnCount(const QModelIndex& parent = {}) const override;
    [[nodiscard]] QVariant data(const QModelIndex& index, int role) const override;
    [[nodiscard]] QVariant headerData(int section, Qt::Orientation orientation,
                                      int role) const override;

private:
    std::shared_ptr<const LiveStore> m_store;
    std::deque<NumberedEvent> m_rows;
};

/// Recorded sessions, the newest first.
class SessionsModel final : public QAbstractTableModel {
    Q_OBJECT

public:
    enum Column { Started, Length, Size, Source, Format, State, ColumnCount };

    using QAbstractTableModel::QAbstractTableModel;

    /// `active` is the session that is being recorded now, or 0.
    void setSessions(std::vector<SessionInfo> sessions, qint64 active);
    [[nodiscard]] const SessionInfo* at(int row) const;
    /// It is being recorded now by this window.
    [[nodiscard]] bool isActive(const SessionInfo& info) const { return info.id == m_active; }

    [[nodiscard]] int rowCount(const QModelIndex& parent = {}) const override;
    [[nodiscard]] int columnCount(const QModelIndex& parent = {}) const override;
    [[nodiscard]] QVariant data(const QModelIndex& index, int role) const override;
    [[nodiscard]] QVariant headerData(int section, Qt::Orientation orientation,
                                      int role) const override;

private:
    std::vector<SessionInfo> m_sessions;
    /// The names of the packet formats in Ukrainian; a recording keeps the whole description.
    std::vector<QString> m_namesUk;
    qint64 m_active = 0;
};

} // namespace ds
