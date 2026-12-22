#include "gui/connection_dialog.h"

#include "gui/text.h"

#include <QBoxLayout>
#include <QCheckBox>
#include <QComboBox>
#include <QCoreApplication>
#include <QDialogButtonBox>
#include <QDir>
#include <QDoubleSpinBox>
#include <QFile>
#include <QFileDialog>
#include <QFormLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QSettings>
#include <QSpinBox>
#include <QStackedWidget>
#include <QStyle>

namespace ds {

namespace {

enum LineQuality { Clean, Noisy, Drops, FallsSilent };

constexpr double kDefaultSilence = 5;

QSpinBox* portBox(int least) {
    auto* const box = new QSpinBox;
    box->setRange(least, 65535);
    box->setButtonSymbols(QAbstractSpinBox::NoButtons);
    return box;
}

void selectData(QComboBox* box, const QVariant& value) {
    if (const int index = box->findData(value); index >= 0) {
        box->setCurrentIndex(index);
    }
}

} // namespace

const std::vector<BuiltInFormat>& builtInFormats() {
    static const std::vector<BuiltInFormat> formats = [] {
        std::vector<BuiltInFormat> result;
        for (const char* const name :
             {"weather-station.json", "motion-sensor.json", "water-tank.json"}) {
            QFile file(QStringLiteral(":/formats/") + QLatin1String(name));
            if (!file.open(QIODevice::ReadOnly)) {
                continue;
            }
            FormatResult format = parsePacketFormat(file.readAll().toStdString());
            if (auto* const good = std::get_if<PacketFormat>(&format)) {
                result.push_back({QString::fromLatin1(name), std::move(*good)});
            }
        }
        return result;
    }();
    return formats;
}

ConnectionDialog::ConnectionDialog(QSettings& settings, QWidget* parent)
    : QDialog(parent), m_settings(settings), m_kind(new QComboBox), m_pages(new QStackedWidget),
      m_format(new QComboBox), m_formatText(new QLabel), m_silence(new QDoubleSpinBox),
      m_afterSilence(new QComboBox), m_error(new QLabel) {
    setWindowTitle(tr("Connect to a device"));

    m_kind->addItem(tr("Built-in simulator"), Simulator);
    if (serialPortsSupported()) {
        m_kind->addItem(tr("Serial port"), Serial);
    }
    m_kind->addItem(tr("TCP connection"), Tcp);
    m_kind->addItem(tr("UDP packets"), Udp);
    buildSourcePages();
    connect(m_kind, &QComboBox::currentIndexChanged, this, [this] {
        m_pages->setCurrentIndex(m_kind->currentData().toInt());
        m_error->clear();
    });

    for (const BuiltInFormat& item : builtInFormats()) {
        m_format->addItem(formatName(item.format), item.file);
    }
    connect(m_format, &QComboBox::currentIndexChanged, this, [this] {
        m_error->clear();
        showFormat();
    });
    auto* const open = new QPushButton(tr("Open file…"));
    open->setAutoDefault(false);
    connect(open, &QPushButton::clicked, this, &ConnectionDialog::askFormat);
    auto* const formatRow = new QHBoxLayout;
    formatRow->addWidget(m_format, 1);
    formatRow->addWidget(open);
    m_formatText->setTextFormat(Qt::PlainText); // these texts come from a file
    m_error->setTextFormat(Qt::PlainText);
    m_formatText->setWordWrap(true);
    m_formatText->setProperty("muted", true);
    m_formatText->setTextInteractionFlags(Qt::TextSelectableByMouse);

    m_silence->setRange(0, 3600);
    m_silence->setDecimals(1);
    m_silence->setSuffix(QStringLiteral(" ") + tr("s"));
    m_silence->setSpecialValueText(tr("off"));
    m_afterSilence->addItem(tr("connect again"), true);
    m_afterSilence->addItem(tr("only show it"), false);
    connect(m_silence, &QDoubleSpinBox::valueChanged, this,
            [this](double value) { m_afterSilence->setEnabled(value > 0); });
    auto* const silenceRow = new QHBoxLayout;
    silenceRow->addWidget(m_silence);
    silenceRow->addWidget(m_afterSilence, 1);
    auto* const silenceText = new QLabel(
        tr("A broken connection often gives no error, and silence is the only sign of it. The "
           "usual limit is 5 s. Make it longer or turn it off (0) for a device that speaks rarely "
           "or only when asked."));
    silenceText->setWordWrap(true);
    silenceText->setProperty("muted", true);

    m_error->setWordWrap(true);
    m_error->setProperty("error", true);

    auto* const buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    QPushButton* const connectButton = buttons->button(QDialogButtonBox::Ok);
    connectButton->setText(tr("Connect"));
    connectButton->setProperty("primary", true);
    buttons->button(QDialogButtonBox::Cancel)->setText(tr("Cancel"));
    connect(buttons, &QDialogButtonBox::accepted, this, &ConnectionDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &ConnectionDialog::reject);

    auto* const form = new QFormLayout;
    form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    form->addRow(tr("Source"), m_kind);
    form->addRow(m_pages);
    form->addRow(tr("Packet format"), formatRow);
    form->addRow(QString(), m_formatText);
    form->addRow(tr("No data for"), silenceRow);
    form->addRow(QString(), silenceText);
    auto* const layout = new QVBoxLayout(this);
    layout->addLayout(form);
    layout->addWidget(m_error);
    layout->addStretch(1);
    layout->addWidget(buttons);
    setMinimumWidth(500);
    load();
}

void ConnectionDialog::buildSourcePages() {
    // In the order of Kind.
    m_pages->addWidget(buildSimulatorPage());
    m_pages->addWidget(buildSerialPage());
    m_pages->addWidget(buildTcpPage());
    m_pages->addWidget(buildUdpPage());
}

QWidget* ConnectionDialog::buildSimulatorPage() {
    m_rate = new QDoubleSpinBox;
    m_rate->setRange(0.1, 20'000);
    m_rate->setDecimals(1);
    m_line = new QComboBox;
    m_line->addItem(tr("clean line"), Clean);
    m_line->addItem(tr("bad line: noise, cut packets, wrong checksums"), Noisy);
    m_line->addItem(tr("the connection breaks every 15 s"), Drops);
    m_line->addItem(tr("the device falls silent after 15 s"), FallsSilent);
    auto* const page = new QWidget;
    auto* const form = new QFormLayout(page);
    form->setContentsMargins(0, 0, 0, 0);
    form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    form->addRow(tr("Packets per second"), m_rate);
    form->addRow(tr("Behaviour"), m_line);
    return page;
}

QWidget* ConnectionDialog::buildSerialPage() {
    m_port = new QComboBox;
    m_port->setEditable(true);
    auto* const again = new QPushButton(tr("Refresh"));
    again->setAutoDefault(false);
    connect(again, &QPushButton::clicked, this, &ConnectionDialog::fillPorts);
    auto* const portRow = new QHBoxLayout;
    portRow->addWidget(m_port, 1);
    portRow->addWidget(again);

    m_baud = new QComboBox;
    m_baud->setEditable(true);
    m_baud->setValidator(new QIntValidator(50, 12'000'000, m_baud));
    for (const int rate : {9600, 19200, 38400, 57600, 115200, 230400, 460800, 921600}) {
        m_baud->addItem(QString::number(rate));
    }
    m_dataBits = new QComboBox;
    for (const int bits : {8, 7, 6, 5}) {
        m_dataBits->addItem(QString::number(bits), bits);
    }
    m_parity = new QComboBox;
    m_parity->addItem(tr("no parity"), static_cast<int>(SerialSettings::Parity::None));
    m_parity->addItem(tr("even"), static_cast<int>(SerialSettings::Parity::Even));
    m_parity->addItem(tr("odd"), static_cast<int>(SerialSettings::Parity::Odd));
    m_stopBits = new QComboBox;
    m_stopBits->addItem(QStringLiteral("1"), 1);
    m_stopBits->addItem(QStringLiteral("2"), 2);
    auto* const bitsRow = new QHBoxLayout;
    bitsRow->addWidget(m_dataBits);
    bitsRow->addWidget(m_parity, 1);
    bitsRow->addWidget(m_stopBits);
    m_flow = new QComboBox;
    m_flow->addItem(tr("none"), static_cast<int>(SerialSettings::FlowControl::None));
    m_flow->addItem(QStringLiteral("RTS/CTS"),
                    static_cast<int>(SerialSettings::FlowControl::Hardware));
    m_flow->addItem(QStringLiteral("XON/XOFF"),
                    static_cast<int>(SerialSettings::FlowControl::Software));

    m_raiseLines = new QCheckBox(tr("Raise DTR and RTS"));
    m_raiseLines->setToolTip(
        toolTipText(tr("Many USB boards send nothing until these two lines are up. Switch it off "
                       "for a board that restarts at every connection.")));
#ifndef Q_OS_WIN
    m_raiseLines->hide(); // here the system raises them on its own
#endif
    auto* const flowRow = new QHBoxLayout;
    flowRow->addWidget(m_flow, 1);
    flowRow->addWidget(m_raiseLines);

    auto* const page = new QWidget;
    auto* const form = new QFormLayout(page);
    form->setContentsMargins(0, 0, 0, 0);
    form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    form->addRow(tr("Port"), portRow);
    form->addRow(tr("Speed, baud"), m_baud);
    form->addRow(tr("Data, parity, stop"), bitsRow);
    form->addRow(tr("Flow control"), flowRow);
    return page;
}

QWidget* ConnectionDialog::buildTcpPage() {
    m_tcpHost = new QLineEdit;
    m_tcpHost->setPlaceholderText(QStringLiteral("192.168.1.50"));
    m_tcpPort = portBox(1);
    auto* const page = new QWidget;
    auto* const form = new QFormLayout(page);
    form->setContentsMargins(0, 0, 0, 0);
    form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    form->addRow(tr("Address"), m_tcpHost);
    form->addRow(tr("Port number"), m_tcpPort);
    return page;
}

QWidget* ConnectionDialog::buildUdpPage() {
    m_udpListen = portBox(1);
    m_udpHost = new QLineEdit;
    m_udpHost->setPlaceholderText(tr("the last device that sent data"));
    m_udpPort = portBox(1);
    auto* const page = new QWidget;
    auto* const form = new QFormLayout(page);
    form->setContentsMargins(0, 0, 0, 0);
    form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    form->addRow(tr("Listen on port"), m_udpListen);
    form->addRow(tr("Send commands to"), m_udpHost);
    form->addRow(tr("Its port number"), m_udpPort);
    auto* const firewall = new QLabel(tr("Nothing arrives? A firewall may block the program."));
    firewall->setProperty("muted", true);
    form->addRow(QString(), firewall);
    return page;
}

void ConnectionDialog::fillPorts() {
    const QString before = m_port->currentText();
    m_port->clear();
    for (const SerialPortItem& port : serialPorts()) {
        m_port->addItem(port.name);
        m_port->setItemData(m_port->count() - 1, toolTipText(port.description), Qt::ToolTipRole);
    }
    if (!before.isEmpty()) {
        m_port->setCurrentText(before);
    }
}

void ConnectionDialog::askFormat() {
    // The examples lie next to the program and are a good start for an own description.
    const QDir examples(QCoreApplication::applicationDirPath() + QStringLiteral("/formats"));
    const QString folder = m_ownFile.isEmpty() ? examples.path() : m_ownFile;
    const QString file = QFileDialog::getOpenFileName(this, tr("Open a packet description"), folder,
                                                      tr("Packet description (*.json)"));
    if (!file.isEmpty()) {
        openFormat(file);
    }
}

bool ConnectionDialog::openFormat(const QString& file) {
    FormatResult result = loadPacketFormat(QFileInfo(file).filesystemFilePath());
    if (const auto* const error = std::get_if<FormatError>(&result)) {
        showError(QFileInfo(file).fileName() + QStringLiteral(". ") + translated(*error), m_format);
        return false;
    }
    m_ownFormat = std::get<PacketFormat>(std::move(result));
    m_ownFile = file;
    addOwnItem(formatName(*m_ownFormat) + QStringLiteral(" (") + QFileInfo(file).fileName() +
               QLatin1Char(')'));
    return true;
}

void ConnectionDialog::addOwnItem(const QString& name) {
    if (const int old = m_format->findData(QString()); old >= 0) {
        m_format->removeItem(old);
    }
    m_format->addItem(name, QString());
    m_format->setCurrentIndex(m_format->count() - 1);
    m_error->clear();
    showFormat();
}

void ConnectionDialog::showFormat() {
    const QString file = m_format->currentData().toString();
    const PacketFormat* format = file.isEmpty() && m_ownFormat ? &*m_ownFormat : nullptr;
    for (const BuiltInFormat& item : builtInFormats()) {
        if (item.file == file) {
            format = &item.format;
        }
    }
    m_formatText->clear();
    if (format != nullptr) {
        m_choice.format = *format;
        QStringList names;
        for (const Field& field : format->fields) {
            names += fieldLabel(field);
        }
        m_formatText->setText(tr("Fields: %1").arg(names.join(QStringLiteral(", "))));
        m_formatText->setToolTip(toolTipText(QString::fromStdString(format->description)));
    }
}

void ConnectionDialog::load() {
    m_settings.beginGroup(QStringLiteral("connection"));
    const auto value = [this](const char* key, const QVariant& standard) {
        return m_settings.value(QLatin1String(key), standard);
    };
    m_rate->setValue(value("rate", 20).toDouble());
    selectData(m_line, value("line", Clean).toInt());
    fillPorts();
    if (const QString port = value("port", QString()).toString(); !port.isEmpty()) {
        m_port->setCurrentText(port);
    }
    m_baud->setCurrentText(value("baud", 115200).toString());
    selectData(m_dataBits, value("dataBits", 8).toInt());
    selectData(m_parity, value("parity", 0).toInt());
    selectData(m_stopBits, value("stopBits", 1).toInt());
    selectData(m_flow, value("flow", 0).toInt());
    m_raiseLines->setChecked(value("raiseLines", true).toBool());
    m_tcpHost->setText(value("tcpHost", QString()).toString());
    m_tcpPort->setValue(value("tcpPort", 4001).toInt());
    m_udpListen->setValue(value("udpListen", 5005).toInt());
    m_udpHost->setText(value("udpHost", QString()).toString());
    m_udpPort->setValue(value("udpPort", 5005).toInt());
    m_silence->setValue(value("silence", kDefaultSilence).toDouble());
    m_afterSilence->setEnabled(m_silence->value() > 0);
    selectData(m_afterSilence, value("reopen", true).toBool());
    selectData(m_kind, value("kind", Simulator).toInt());
    m_pages->setCurrentIndex(m_kind->currentData().toInt());
    const QString file = value("format", QString()).toString();
    m_ownFile = value("formatFile", QString()).toString();
    m_settings.endGroup();
    if (!m_ownFile.isEmpty() && file.isEmpty()) {
        // The item is there even when the file is not: another format in its place would turn all
        // packets into broken ones without a word.
        addOwnItem(QFileInfo(m_ownFile).fileName());
        openFormat(m_ownFile);
    } else {
        selectData(m_format, file);
        showFormat();
    }
}

void ConnectionDialog::save() {
    m_settings.beginGroup(QStringLiteral("connection"));
    m_settings.setValue(QStringLiteral("kind"), m_kind->currentData());
    m_settings.setValue(QStringLiteral("rate"), m_rate->value());
    m_settings.setValue(QStringLiteral("line"), m_line->currentData());
    m_settings.setValue(QStringLiteral("port"), m_port->currentText());
    m_settings.setValue(QStringLiteral("baud"), m_baud->currentText());
    m_settings.setValue(QStringLiteral("dataBits"), m_dataBits->currentData());
    m_settings.setValue(QStringLiteral("parity"), m_parity->currentData());
    m_settings.setValue(QStringLiteral("stopBits"), m_stopBits->currentData());
    m_settings.setValue(QStringLiteral("flow"), m_flow->currentData());
    m_settings.setValue(QStringLiteral("raiseLines"), m_raiseLines->isChecked());
    m_settings.setValue(QStringLiteral("tcpHost"), m_tcpHost->text().trimmed());
    m_settings.setValue(QStringLiteral("tcpPort"), m_tcpPort->value());
    m_settings.setValue(QStringLiteral("udpListen"), m_udpListen->value());
    m_settings.setValue(QStringLiteral("udpHost"), m_udpHost->text().trimmed());
    m_settings.setValue(QStringLiteral("udpPort"), m_udpPort->value());
    m_settings.setValue(QStringLiteral("silence"), m_silence->value());
    m_settings.setValue(QStringLiteral("reopen"), m_afterSilence->currentData());
    m_settings.setValue(QStringLiteral("format"), m_format->currentData());
    m_settings.setValue(QStringLiteral("formatFile"), m_ownFile);
    m_settings.endGroup();
}

void ConnectionDialog::showError(const QString& text, QWidget* where) {
    m_error->setText(text);
    where->setFocus();
}

std::optional<SourceSettings> ConnectionDialog::readSource() {
    using std::chrono::milliseconds;
    switch (static_cast<Kind>(m_kind->currentData().toInt())) {
    case Simulator: {
        SimulatorSettings simulator;
        simulator.device.packetsPerSecond = m_rate->value();
        simulator.device.leaveLimits = true;
        switch (static_cast<LineQuality>(m_line->currentData().toInt())) {
        case Clean:
            break;
        case Noisy:
            simulator.device.faults = {
                .noise = 0.05, .cut = 0.03, .badChecksum = 0.03, .shuffledReads = true};
            break;
        case Drops:
            simulator.disconnectAfter = milliseconds(15'000);
            break;
        case FallsSilent:
            simulator.silentAfter = milliseconds(15'000);
            break;
        }
        return simulator;
    }
    case Serial: {
        SerialSettings serial;
        serial.port = m_port->currentText().trimmed();
        if (serial.port.isEmpty()) {
            showError(tr("Choose a serial port. If the list is empty, plug the device in and "
                         "press Refresh."),
                      m_port);
            return std::nullopt;
        }
        serial.baudRate = m_baud->currentText().toInt();
        if (serial.baudRate <= 0) {
            showError(tr("Enter the speed of the port"), m_baud);
            return std::nullopt;
        }
        serial.dataBits = m_dataBits->currentData().toInt();
        serial.parity = static_cast<SerialSettings::Parity>(m_parity->currentData().toInt());
        serial.stopBits = m_stopBits->currentData().toInt();
        serial.flowControl =
            static_cast<SerialSettings::FlowControl>(m_flow->currentData().toInt());
        serial.raiseLines = m_raiseLines->isChecked();
        return serial;
    }
    case Tcp: {
        TcpSettings tcp{m_tcpHost->text().trimmed(), static_cast<quint16>(m_tcpPort->value())};
        if (tcp.host.isEmpty()) {
            showError(tr("Enter the address of the device"), m_tcpHost);
            return std::nullopt;
        }
        return tcp;
    }
    case Udp:
        return UdpSettings{static_cast<quint16>(m_udpListen->value()), m_udpHost->text().trimmed(),
                           static_cast<quint16>(m_udpPort->value())};
    }
    return std::nullopt;
}

void ConnectionDialog::accept() {
    // The stick with the file may have been plugged in since the window was opened.
    if (m_format->currentData().toString().isEmpty() && !m_ownFormat && !openFormat(m_ownFile)) {
        return;
    }
    std::optional<SourceSettings> source = readSource();
    if (!source) {
        return;
    }
    m_choice.source = *std::move(source);
    m_choice.policy = {};
    m_choice.policy.silenceLimit =
        std::chrono::milliseconds(static_cast<qint64>(m_silence->value() * 1000));
    m_choice.policy.reopenWhenSilent = m_afterSilence->currentData().toBool();
    save();
    QDialog::accept();
}

} // namespace ds
