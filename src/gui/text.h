#pragma once

#include "core/live_store.h"

#include <QString>

namespace ds {

/// Texts that several parts of the window share.

[[nodiscard]] bool ukrainian();
void setUkrainian(bool on);

[[nodiscard]] QString fieldLabel(const Field& field);
[[nodiscard]] QString unitText(const Field& field);
[[nodiscard]] QString formatName(const PacketFormat& format);
/// The source of a session as it is stored, for example "Simulator" or "COM5, 9600 baud".
[[nodiscard]] QString sourceText(const QString& stored);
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
/// Makes a tooltip that shows the text exactly as it is and breaks long lines. Texts of devices
/// and files may contain tags; Qt would obey them and even load a picture from the network.
[[nodiscard]] QString toolTipText(const QString& text);

} // namespace ds
