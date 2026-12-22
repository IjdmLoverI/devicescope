#pragma once

#include <cstdint>
#include <optional>
#include <span>
#include <string>

namespace ds {

/// What is known about a serial port. USB adapters have a vendor, a product and often a serial
/// number; built-in and virtual ports have only a name.
struct PortIdentity {
    std::string name;
    std::uint16_t vendor = 0;
    std::uint16_t product = 0;
    std::string serialNumber;

    [[nodiscard]] bool hasUsbId() const { return vendor != 0 || product != 0; }
};

/// Finds the port of the same device after it was unplugged and plugged in again. The system may
/// give it another name, and may give its old name to another device.
[[nodiscard]] std::optional<std::string> findSamePort(const PortIdentity& wanted,
                                                      std::span<const PortIdentity> available);

} // namespace ds
