#pragma once

#include "core/live_store.h"

#include <QString>

namespace ds {

/// Texts that several parts of the window share.

[[nodiscard]] bool ukrainian();
void setUkrainian(bool on);

[[nodiscard]] QString fieldLabel(const Field& field);
[[nodiscard]] QString fieldValue(const Field& field, double value);
/// Translates a message of the core. With a format, names of fields in it are translated too.
[[nodiscard]] QString translated(const Message& message, const PacketFormat* format = nullptr);
[[nodiscard]] QString translated(const FormatError& error);
[[nodiscard]] QString stateText(LinkState state);
/// "14:03:05.120", local time.
[[nodiscard]] QString clockText(std::int64_t wallMs);
/// "1:02:03"
[[nodiscard]] QString durationText(Micros time);
[[nodiscard]] QString sizeText(double bytes);

} // namespace ds
