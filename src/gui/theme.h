#pragma once

#include <QApplication>
#include <QColor>

#include <array>

namespace ds {

enum class ThemeChoice { System, Light, Dark };

/// All colours of the program. The line colours differ enough also for people with colour
/// blindness; they are always used in this order, and a field keeps its colour.
struct Theme {
    bool dark = false;
    QColor window;
    QColor panel;
    QColor text;
    QColor muted;
    QColor grid;
    QColor border;
    /// For lines, marks and frames.
    QColor accent;
    /// Under white text: buttons and chosen rows. The accent of the dark theme is too pale there.
    QColor fill;
    QColor good;
    QColor warning;
    QColor bad;
    /// Text on the panel in the meaning of "good" and "bad"; darker or lighter than the marks.
    QColor goodText;
    QColor badText;
    std::array<QColor, 8> lines;

    [[nodiscard]] static const Theme& current();
    [[nodiscard]] QColor line(std::size_t index) const { return lines[index % lines.size()]; }
};

/// Sets the palette and the style of the whole program. System follows the operating system.
void applyTheme(QApplication& app, ThemeChoice choice);
void applyColors(QApplication& app, bool dark);

} // namespace ds
