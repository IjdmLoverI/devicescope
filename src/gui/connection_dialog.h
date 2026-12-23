#pragma once

#include "engine/link.h"

#include <QDialog>

class QCheckBox;
class QComboBox;
class QFormLayout;
class QLabel;
class QLineEdit;
class QDoubleSpinBox;
class QSettings;
class QSpinBox;
class QStackedWidget;

namespace ds {

/// Everything that is needed to start a session.
struct ConnectionChoice {
    SourceSettings source;
    PacketFormat format;
    LinkPolicy policy;
};

/// The packet descriptions that come with the program.
struct BuiltInFormat {
    QString file;
    PacketFormat format;
};
[[nodiscard]] const std::vector<BuiltInFormat>& builtInFormats();

/// Asks for the source, its settings, the packet format and the limit of silence. The values are
/// remembered for the next time.
class ConnectionDialog final : public QDialog {
    Q_OBJECT

public:
    explicit ConnectionDialog(QSettings& settings, QWidget* parent = nullptr);

    /// The accepted values.
    [[nodiscard]] const ConnectionChoice& choice() const { return m_choice; }
    /// Reads a packet description. A mistake in it is shown under the list.
    bool openFormat(const QString& file);

    void accept() override;

private:
    enum Kind { Simulator, Serial, Tcp, Udp };

    void buildSourcePages();
    QWidget* buildSimulatorPage();
    QWidget* buildSerialPage();
    QWidget* buildTcpPage();
    QWidget* buildUdpPage();
    void fillPorts();
    void askFormat();
    void addOwnItem(const QString& name);
    void showFormat();
    void load();
    void save();
    [[nodiscard]] std::optional<SourceSettings> readSource();
    void showError(const QString& text, QWidget* where);

    QSettings& m_settings;
    ConnectionChoice m_choice;
    /// Empty while the file is missing or has a mistake.
    std::optional<PacketFormat> m_ownFormat;
    QString m_ownFile;

    QComboBox* m_kind;
    QStackedWidget* m_pages;

    QDoubleSpinBox* m_rate = nullptr;
    QComboBox* m_line = nullptr;

    QComboBox* m_port = nullptr;
    QComboBox* m_baud = nullptr;
    QComboBox* m_dataBits = nullptr;
    QComboBox* m_parity = nullptr;
    QComboBox* m_stopBits = nullptr;
    QComboBox* m_flow = nullptr;
    QCheckBox* m_raiseLines = nullptr;

    QLineEdit* m_tcpHost = nullptr;
    QSpinBox* m_tcpPort = nullptr;

    QSpinBox* m_udpListen = nullptr;
    QLineEdit* m_udpHost = nullptr;
    QSpinBox* m_udpPort = nullptr;

    QComboBox* m_format;
    QLabel* m_formatText;
    QDoubleSpinBox* m_silence;
    QComboBox* m_afterSilence;
    QLabel* m_error;
};

} // namespace ds
