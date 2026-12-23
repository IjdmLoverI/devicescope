#pragma once

#include "core/live_store.h"

#include <QAbstractTableModel>
#include <QWidget>

class QComboBox;
class QDoubleSpinBox;
class QLabel;
class QLineEdit;
class QListWidget;
class QPushButton;
class QSettings;
class QTableView;

namespace ds {

class ElidedLabel;

/// Sent commands with their answers, the newest first.
class CommandsModel final : public QAbstractTableModel {
    Q_OBJECT

public:
    enum Column { Time, Name, Result, ColumnCount };

    using QAbstractTableModel::QAbstractTableModel;

    void setRecords(std::vector<CommandRecord> records);

    [[nodiscard]] int rowCount(const QModelIndex& parent = {}) const override;
    [[nodiscard]] int columnCount(const QModelIndex& parent = {}) const override;
    [[nodiscard]] QVariant data(const QModelIndex& index, int role) const override;
    [[nodiscard]] QVariant headerData(int section, Qt::Orientation orientation,
                                      int role) const override;

private:
    [[nodiscard]] static QString resultText(const CommandRecord& record);

    std::vector<CommandRecord> m_records;
};

/// Sends a line or a saved command and shows the answer.
class SendPage final : public QWidget {
    Q_OBJECT

public:
    explicit SendPage(QSettings& settings, QWidget* parent = nullptr);

    /// `canSend` is false when there is nothing to send to.
    void refresh(const LiveStore* store, bool canSend);

signals:
    void sendRequested(const ds::Command& command);

protected:
    void changeEvent(QEvent* event) override;

private:
    void setTexts();
    [[nodiscard]] Command fromForm() const;
    void toForm(const Command& command);
    void send();
    void saveCommand();
    void deleteCommand();
    void loadCommands();
    void storeCommands();
    void fillList();
    void updateButtons();

    QSettings& m_settings;
    std::vector<Command> m_saved;
    bool m_canSend = false;

    QListWidget* m_list;
    QPushButton* m_delete;
    QLabel* m_savedLabel;
    QLineEdit* m_line;
    QComboBox* m_encoding;
    QComboBox* m_lineEnd;
    QComboBox* m_wait;
    QLineEdit* m_reply;
    QDoubleSpinBox* m_timeout;
    QPushButton* m_send;
    QPushButton* m_save;
    ElidedLabel* m_hint;
    CommandsModel* m_model;
    QTableView* m_table;
};

} // namespace ds
