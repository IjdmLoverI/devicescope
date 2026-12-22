#include "core/port_match.h"

namespace ds {

std::optional<std::string> findSamePort(const PortIdentity& wanted,
                                        std::span<const PortIdentity> available) {
    if (!wanted.hasUsbId()) {
        for (const PortIdentity& port : available) {
            if (port.name == wanted.name) {
                return port.name;
            }
        }
        return std::nullopt;
    }
    const PortIdentity* onlyOne = nullptr;
    int sameKind = 0;
    for (const PortIdentity& port : available) {
        if (port.vendor != wanted.vendor || port.product != wanted.product ||
            port.serialNumber != wanted.serialNumber) {
            continue;
        }
        if (port.name == wanted.name || !wanted.serialNumber.empty()) {
            return port.name;
        }
        onlyOne = &port;
        ++sameKind;
    }
    // Without a serial number two equal adapters cannot be told apart, so take none of them.
    return sameKind == 1 ? std::optional(onlyOne->name) : std::nullopt;
}

} // namespace ds
