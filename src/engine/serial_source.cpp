#include "engine/serial_source.h"

#include <QFileInfo>
#include <QSerialPortInfo>

namespace ds {

namespace {

constexpr std::chrono::milliseconds kPresenceCheck{500};
constexpr qint64 kReadBuffer = qint64{1024} * 1024;

std::vector<PortIdentity> availablePorts() {
    std::vector<PortIdentity> result;
    for (const QSerialPortInfo& info : QSerialPortInfo::availablePorts()) {
        result.push_back({info.portName().toStdString(), info.vendorIdentifier(),
                          info.productIdentifier(), info.serialNumber().toStdString()});
    }
    return result;
}

} // namespace

bool serialPortsSupported() {
    return true;
}

std::vector<SerialPortItem> serialPorts() {
    std::vector<SerialPortItem> result;
    for (const QSerialPortInfo& info : QSerialPortInfo::availablePorts()) {
        result.push_back({info.portName(), info.description()});
    }
    return result;
}

SerialSource::SerialSource(SerialSettings settings,
                           std::shared_ptr<std::optional<PortIdentity>> device)
    : m_settings(std::move(settings)), m_device(std::move(device)) {
    m_port.setReadBufferSize(kReadBuffer);
    connect(&m_port, &QSerialPort::readyRead, this, [this] { emit received(m_port.readAll()); });
    connect(&m_port, &QSerialPort::bytesWritten, this, &SerialSource::bytesWritten);
    connect(&m_port, &QSerialPort::errorOccurred, this, [this](QSerialPort::SerialPortError error) {
        // Before the port is open, open() itself reports the error.
        if (error != QSerialPort::NoError && m_port.isOpen()) {
            fail(systemMessage(m_port.errorString()));
        }
    });
    // On Linux a pulled out device may give no error at all: reading just returns nothing, and
    // Qt keeps quiet about it. But its file in /dev goes away.
    m_presence.setInterval(kPresenceCheck);
    connect(&m_presence, &QTimer::timeout, this, [this] {
        const QString name = m_port.portName();
        const bool absolute = name.startsWith(QLatin1Char('/'));
        if (!QFileInfo::exists(absolute ? name : QStringLiteral("/dev/") + name)) {
            fail(Message(QT_TRANSLATE_NOOP("Link", "The device is not plugged in")));
        }
    });
}

void SerialSource::open() {
    QString name = m_settings.port;
    const std::vector<PortIdentity> ports = availablePorts();
    if (*m_device) {
        const auto found = findSamePort(**m_device, ports);
        // Virtual ports are missing from the system list; try the old name for them.
        if (!found && (*m_device)->hasUsbId()) {
            fail(Message(QT_TRANSLATE_NOOP("Link", "The device is not plugged in")));
            return;
        }
        if (found) {
            name = QString::fromStdString(*found);
        }
    }
    m_port.setPortName(name);
    m_port.setBaudRate(m_settings.baudRate);
    m_port.setDataBits(static_cast<QSerialPort::DataBits>(m_settings.dataBits));
    switch (m_settings.parity) {
    case SerialSettings::Parity::None:
        m_port.setParity(QSerialPort::NoParity);
        break;
    case SerialSettings::Parity::Even:
        m_port.setParity(QSerialPort::EvenParity);
        break;
    case SerialSettings::Parity::Odd:
        m_port.setParity(QSerialPort::OddParity);
        break;
    }
    m_port.setStopBits(m_settings.stopBits == 2 ? QSerialPort::TwoStop : QSerialPort::OneStop);
    switch (m_settings.flowControl) {
    case SerialSettings::FlowControl::None:
        m_port.setFlowControl(QSerialPort::NoFlowControl);
        break;
    case SerialSettings::FlowControl::Hardware:
        m_port.setFlowControl(QSerialPort::HardwareControl);
        break;
    case SerialSettings::FlowControl::Software:
        m_port.setFlowControl(QSerialPort::SoftwareControl);
        break;
    }
    if (!m_port.open(QIODevice::ReadWrite)) {
        fail(systemMessage(m_port.errorString()));
        return;
    }
    setLines();
    if (!*m_device) {
        *m_device = PortIdentity{name.toStdString(), 0, 0, {}};
        for (const PortIdentity& port : ports) {
            if (port.name == name.toStdString()) {
                *m_device = port;
            }
        }
    }
#ifdef Q_OS_UNIX
    m_presence.start();
#endif
    emit opened();
}

void SerialSource::setLines() {
#ifdef Q_OS_WIN
    // Not every driver knows these lines, for example not those of virtual and Bluetooth ports. The
    // port works without them, so an error here is no reason to give up.
    const QSignalBlocker blocker(m_port);
    m_port.setDataTerminalReady(m_settings.raiseLines);
    if (m_settings.flowControl != SerialSettings::FlowControl::Hardware) {
        m_port.setRequestToSend(m_settings.raiseLines);
    }
    m_port.clearError();
#endif
}

void SerialSource::close() {
    m_presence.stop();
    m_port.disconnect(this);
    if (m_port.isOpen()) {
        // Bytes that the device does not take would hold the close() of some systems for long.
        m_port.clear(QSerialPort::Output);
        m_port.close();
    }
}

bool SerialSource::writeBytes(const QByteArray& bytes) {
    return m_port.write(bytes) == bytes.size();
}

} // namespace ds
