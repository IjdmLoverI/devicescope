#pragma once

#include "core/port_match.h"
#include "engine/source_settings.h"

#include <QSerialPort>
#include <QTimer>

namespace ds {

class SerialSource final : public Source {
    Q_OBJECT

public:
    /// `device` is filled at the first good connection and then used to find the same device
    /// again, also under another port name.
    SerialSource(SerialSettings settings, std::shared_ptr<std::optional<PortIdentity>> device);
    void open() override;
    void close() override;

private:
    bool writeBytes(const QByteArray& bytes) override;
    void setLines();

    SerialSettings m_settings;
    std::shared_ptr<std::optional<PortIdentity>> m_device;
    QSerialPort m_port;
    QTimer m_presence{this};
};

} // namespace ds
