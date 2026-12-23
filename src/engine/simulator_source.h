#pragma once

#include "engine/source_settings.h"

#include <QTimer>

namespace ds {

/// The built-in device, so that the program can be tried with no hardware.
class SimulatorSource final : public Source {
    Q_OBJECT

public:
    SimulatorSource(const PacketFormat& format, SimulatorSettings settings);
    void open() override;
    void close() override;

private:
    using Clock = std::chrono::steady_clock;

    bool writeBytes(const QByteArray& bytes) override;
    void step();

    SimulatorSettings m_settings;
    DeviceSimulator m_device;
    QTimer m_timer;
    Clock::time_point m_openedAt;
    Clock::time_point m_last;
};

} // namespace ds
