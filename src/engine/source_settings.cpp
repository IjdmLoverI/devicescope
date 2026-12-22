#include "engine/source_settings.h"

#include "engine/network_sources.h"
#include "engine/replay_source.h"
#include "engine/simulator_source.h"

#ifdef DS_WITH_SERIAL
#include "engine/serial_source.h"
#endif

namespace ds {

namespace {

template <typename... Visitors> struct Overloaded : Visitors... {
    using Visitors::operator()...;
};

} // namespace

SourceFactory sourceFactory(const SourceSettings& settings, const PacketFormat& format) {
    return std::visit(
        Overloaded{
            [&](const SimulatorSettings& simulator) -> SourceFactory {
                return [simulator, format, attempt = 0U]() mutable -> std::unique_ptr<Source> {
                    SimulatorSettings next = simulator;
                    next.device.seed += attempt++;
                    return std::make_unique<SimulatorSource>(format, next);
                };
            },
            [](const TcpSettings& tcp) -> SourceFactory {
                return [tcp] { return std::make_unique<TcpSource>(tcp); };
            },
            [](const UdpSettings& udp) -> SourceFactory {
                return [udp] { return std::make_unique<UdpSource>(udp); };
            },
            [](const ReplaySettings& replay) -> SourceFactory {
                return [replay] { return std::make_unique<ReplaySource>(replay); };
            },
            []([[maybe_unused]] const SerialSettings& serial) -> SourceFactory {
#ifdef DS_WITH_SERIAL
                // The identity of the device is kept between attempts.
                return [serial, device = std::make_shared<std::optional<PortIdentity>>()] {
                    return std::make_unique<SerialSource>(serial, device);
                };
#else
                return {};
#endif
            },
        },
        settings);
}

QString describe(const SourceSettings& settings) {
    return std::visit(
        Overloaded{
            [](const SimulatorSettings&) { return QStringLiteral("Simulator"); },
            [](const TcpSettings& tcp) {
                return QStringLiteral("TCP %1:%2").arg(tcp.host).arg(tcp.port);
            },
            [](const UdpSettings& udp) { return QStringLiteral("UDP :%1").arg(udp.listenPort); },
            [](const ReplaySettings& replay) {
                return QStringLiteral("Recording %1").arg(replay.session);
            },
            [](const SerialSettings& serial) {
                return QStringLiteral("%1, %2 baud").arg(serial.port).arg(serial.baudRate);
            },
        },
        settings);
}

#ifndef DS_WITH_SERIAL
bool serialPortsSupported() {
    return false;
}
std::vector<SerialPortItem> serialPorts() {
    return {};
}
#endif

} // namespace ds
