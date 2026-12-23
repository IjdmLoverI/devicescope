#include "gui/text.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QLocale>

#include <algorithm>
#include <cmath>
#include <utility>

namespace ds {

namespace {

bool& ukrainianFlag() {
    static bool on = false;
    return on;
}

QString say(const char* text) {
    return QCoreApplication::translate("Text", text);
}

} // namespace

bool ukrainian() {
    return ukrainianFlag();
}

void setUkrainian(bool on) {
    ukrainianFlag() = on;
}

QString fieldLabel(const Field& field) {
    return QString::fromStdString(ukrainian() ? field.labelUk : field.label);
}

QString unitText(const Field& field) {
    return QString::fromStdString(ukrainian() ? field.unitUk : field.unit);
}

QString formatName(const PacketFormat& format) {
    return QString::fromStdString(ukrainian() ? format.nameUk : format.name);
}

QString sourceText(const QString& stored) {
    if (stored == QLatin1String("Simulator")) {
        return say(QT_TRANSLATE_NOOP("Text", "Simulator"));
    }
    const QLatin1String baud(" baud");
    return stored.endsWith(baud) ? stored.chopped(baud.size()) + QLatin1Char(' ') +
                                       say(QT_TRANSLATE_NOOP("Text", "baud"))
                                 : stored;
}

QString fieldValue(const Field& field, double value) {
    if (!std::isfinite(value)) {
        return QStringLiteral("—");
    }
    if (isYesNo(field)) {
        return value != 0 ? say(QT_TRANSLATE_NOOP("Text", "yes"))
                          : say(QT_TRANSLATE_NOOP("Text", "no"));
    }
    return QString::number(value, 'f', field.decimals);
}

QString translated(const Message& message, const PacketFormat* format) {
    const QString source = QString::fromUtf8(message.text);
    QString text = source;
    for (const char* const context :
         {"Link", "Limit", "Command", "Recorder", "Web", "FormatError"}) {
        text = QCoreApplication::translate(context, message.text);
        if (text != source) {
            break;
        }
    }
    // An event about a field names it; the name and the unit have translations of their own.
    const Field* field = nullptr;
    if (format != nullptr && ukrainian()) {
        const auto found = std::ranges::find_if(format->fields, [&message](const Field& item) {
            return std::ranges::find(message.args, item.label) != message.args.end();
        });
        field = found != format->fields.end() ? &*found : nullptr;
    }
    // One pass over the template, so that "%1" inside an argument stays as it is.
    QString result;
    for (qsizetype i = 0; i < text.size(); ++i) {
        const int index =
            text[i] == QLatin1Char('%') && i + 1 < text.size() ? text[i + 1].digitValue() - 1 : -1;
        if (index < 0 || std::cmp_greater_equal(index, message.args.size())) {
            result += text[i];
            continue;
        }
        const std::string& argument = message.args[static_cast<std::size_t>(index)];
        const std::string unit = " " + (field != nullptr ? field->unit : std::string());
        if (field != nullptr && argument == field->label) {
            result += fieldLabel(*field);
        } else if (field != nullptr && unit.size() > 1 && argument.ends_with(unit)) { // "41 hPa"
            result += QString::fromStdString(argument.substr(0, argument.size() - unit.size())) +
                      QLatin1Char(' ') + unitText(*field);
        } else {
            result += QString::fromStdString(argument);
        }
        ++i;
    }
    return result;
}

QString translated(const FormatError& error) {
    QString place;
    if (error.line > 0) {
        place =
            say(QT_TRANSLATE_NOOP("Text", "Line %1, column %2")).arg(error.line).arg(error.column);
    }
    if (!error.path.empty()) {
        place += (place.isEmpty() ? QString() : QStringLiteral(", ")) +
                 QString::fromStdString(error.path);
    }
    const QString text = translated(error.message);
    return place.isEmpty() ? text : place + QStringLiteral(": ") + text;
}

QString stateText(LinkState state) {
    switch (state) {
    case LinkState::Stopped:
        return say(QT_TRANSLATE_NOOP("Text", "Not connected"));
    case LinkState::Connecting:
        return say(QT_TRANSLATE_NOOP("Text", "Connecting"));
    case LinkState::Connected:
        return say(QT_TRANSLATE_NOOP("Text", "Connected"));
    case LinkState::Silent:
        return say(QT_TRANSLATE_NOOP("Text", "Silent"));
    case LinkState::Waiting:
        return say(QT_TRANSLATE_NOOP("Text", "Reconnecting"));
    case LinkState::Ended:
        return say(QT_TRANSLATE_NOOP("Text", "Replay finished"));
    }
    return {};
}

QString clockText(std::int64_t wallMs) {
    return QDateTime::fromMSecsSinceEpoch(wallMs).toString(QStringLiteral("HH:mm:ss.zzz"));
}

QString durationText(Micros time) {
    const auto seconds = std::chrono::duration_cast<std::chrono::seconds>(time).count();
    return QStringLiteral("%1:%2:%3")
        .arg(seconds / 3600)
        .arg(seconds / 60 % 60, 2, 10, QLatin1Char('0'))
        .arg(seconds % 60, 2, 10, QLatin1Char('0'));
}

QString sizeText(double bytes) {
    static constexpr std::array kUnits{
        QT_TRANSLATE_NOOP("Text", "B"), QT_TRANSLATE_NOOP("Text", "KB"),
        QT_TRANSLATE_NOOP("Text", "MB"), QT_TRANSLATE_NOOP("Text", "GB")};
    std::size_t unit = 0;
    while (bytes >= 1000 && unit + 1 < kUnits.size()) {
        bytes /= 1000;
        ++unit;
    }
    return QStringLiteral("%1 %2")
        .arg(bytes, 0, 'f', unit == 0 || bytes >= 100 ? 0 : 1)
        .arg(say(kUnits.at(unit)));
}

QString toolTipText(const QString& text) {
    if (text.isEmpty()) {
        return {};
    }
    return QStringLiteral("<qt>") +
           text.toHtmlEscaped().replace(QLatin1Char('\n'), QLatin1String("<br>")) +
           QStringLiteral("</qt>");
}

} // namespace ds
