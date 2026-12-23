#pragma once

#include "core/device_simulator.h"
#include "engine/source.h"

#include <QString>

#include <functional>
#include <memory>
#include <variant>

namespace ds {

struct SerialSettings {
    enum class Parity { None, Even, Odd };
    enum class FlowControl { None, Hardware, Software };
    QString port;
    int baudRate = 115200;
    int dataBits = 8;
    Parity parity = Parity::None;
    int stopBits = 1;
    FlowControl flowControl = FlowControl::None;
    /// Raise DTR and RTS after opening. Many USB boards send nothing until DTR is up, but some
    /// others restart when it goes up. On Linux the system raises both on its own.
    bool raiseLines = true;
};

struct TcpSettings {
    QString host;
    quint16 port = 0;
};

struct UdpSettings {
    /// The local port to listen on.
    quint16 listenPort = 0;
    /// Where to send commands. When it is empty, they go to the last device that sent data.
    QString host;
    quint16 port = 0;
};

struct SimulatorSettings {
    SimulatorConfig device{};
    /// The device drops the connection after this time. Zero: never.
    std::chrono::milliseconds disconnectAfter{0};
    /// The device stops sending after this time, but the connection stays open. Zero: never.
    std::chrono::milliseconds silentAfter{0};
};

struct ReplaySettings {
    QString database;
    qint64 session = 0;
    /// The start of the recording, milliseconds since 1970.
    qint64 startedMs = 0;
    /// 1 is the real speed, 0 is as fast as possible.
    double speed = 1;
};

using SourceSettings =
    std::variant<SimulatorSettings, SerialSettings, TcpSettings, UdpSettings, ReplaySettings>;

/// Makes a new source for every attempt.
using SourceFactory = std::function<std::unique_ptr<Source>()>;

[[nodiscard]] SourceFactory sourceFactory(const SourceSettings& settings,
                                          const PacketFormat& format);

/// Short text for the session list, for example "TCP 192.168.1.5:4001".
[[nodiscard]] QString describe(const SourceSettings& settings);

/// False when the program was built without the Qt Serial Port module.
[[nodiscard]] bool serialPortsSupported();

struct SerialPortItem {
    QString name;
    QString description;
};
[[nodiscard]] std::vector<SerialPortItem> serialPorts();

} // namespace ds
