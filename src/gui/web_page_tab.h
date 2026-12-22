#pragma once

#include "web/web_server.h"

#include <QWidget>

class QCheckBox;
class QComboBox;
class QLabel;
class QPushButton;
class QSettings;
class QSpinBox;

namespace ds {

/// Turns the web view on and shows its address. It is always off after the start of the program:
/// an open port is a decision, not a leftover.
class WebPageTab final : public QWidget {
    Q_OBJECT

public:
    WebPageTab(std::shared_ptr<const CurrentStore> current, QSettings& settings,
               QWidget* parent = nullptr);

    void refresh();
    /// Turns the page on for this computer only.
    void startLocal(int port);
    [[nodiscard]] const WebServer& server() const { return m_server; }

protected:
    void changeEvent(QEvent* event) override;

private:
    void setTexts();
    void restart();
    void showState();

    WebServer m_server;
    QSettings& m_settings;
    std::string m_code;
    Message m_error;

    QCheckBox* m_on;
    QComboBox* m_scope;
    QLabel* m_portLabel;
    QSpinBox* m_port;
    QLabel* m_state;
    QLabel* m_address;
    QLabel* m_warning;
};

} // namespace ds
