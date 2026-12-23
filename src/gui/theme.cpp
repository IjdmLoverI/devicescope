#include "gui/theme.h"

#include <QPalette>
#include <QStyle>
#include <QStyleFactory>
#include <QStyleHints>

namespace ds {

namespace {

Theme makeTheme(bool dark) {
    Theme theme;
    theme.dark = dark;
    theme.window = dark ? 0x0F1113 : 0xF3F4F6;
    theme.panel = dark ? 0x191919 : 0xFFFFFF;
    theme.text = dark ? 0xEFEFEF : 0x191919;
    theme.muted = dark ? 0xA3A3A3 : 0x5F6368;
    theme.grid = dark ? 0x303030 : 0xE7E7E7;
    theme.border = dark ? 0x3A3D40 : 0xD3D6DA;
    theme.accent = dark ? 0x338CED : 0x2370CD;
    theme.fill = 0x2370CD;
    theme.good = 0x0AAC23;
    theme.warning = 0xFBB315;
    theme.bad = 0xDC3C3D;
    theme.goodText = dark ? 0x53C556 : 0x006C10;
    theme.badText = dark ? 0xFF8A8A : 0xB3261E;
    theme.lines = dark ? std::array<QColor, 8>{0x338CED, 0xE76624, 0x00A888, 0xD28E05,
                                               0xE24D8B, 0x0AAC23, 0x9887EF, 0xEB6263}
                       : std::array<QColor, 8>{0x257DE0, 0xF47230, 0x00B894, 0xF2A600,
                                               0xEE7FAC, 0x008A17, 0x6A4CE2, 0xEC4647};
    return theme;
}

Theme& activeTheme() {
    static Theme theme = makeTheme(false);
    return theme;
}

QPalette paletteOf(const Theme& theme) {
    QPalette palette;
    palette.setColor(QPalette::Window, theme.window);
    palette.setColor(QPalette::WindowText, theme.text);
    palette.setColor(QPalette::Base, theme.panel);
    palette.setColor(QPalette::AlternateBase, theme.window);
    palette.setColor(QPalette::Text, theme.text);
    palette.setColor(QPalette::Button, theme.panel);
    palette.setColor(QPalette::ButtonText, theme.text);
    palette.setColor(QPalette::BrightText, theme.bad);
    palette.setColor(QPalette::ToolTipBase, theme.panel);
    palette.setColor(QPalette::ToolTipText, theme.text);
    palette.setColor(QPalette::PlaceholderText, theme.muted);
    palette.setColor(QPalette::Highlight, theme.fill);
    palette.setColor(QPalette::HighlightedText, Qt::white);
    palette.setColor(QPalette::Link, theme.accent);
    palette.setColor(QPalette::Mid, theme.border);
    palette.setColor(QPalette::Accent, theme.accent);
    for (const QPalette::ColorRole role :
         {QPalette::WindowText, QPalette::Text, QPalette::ButtonText}) {
        QColor pale = theme.muted;
        pale.setAlpha(140);
        palette.setColor(QPalette::Disabled, role, pale);
    }
    return palette;
}

QString styleSheetOf(const Theme& theme) {
    return QStringLiteral(R"(
        QToolTip { color: %1; background: %2; border: 1px solid %3; padding: 4px; }
        QToolBar { background: %2; border: none; border-bottom: 1px solid %3; padding: 6px 8px;
                   spacing: 6px; }
        QPushButton { background: %2; border: 1px solid %3; border-radius: 6px;
                      padding: 5px 12px; }
        QPushButton:hover { border-color: %4; }
        QPushButton:focus { border: 2px solid %4; padding: 4px 11px; }
        QPushButton:pressed, QPushButton:checked { background: %5; }
        QPushButton:disabled { color: %6; }
        QPushButton[primary="true"] { background: %9; border-color: %9; color: white;
                                      font-weight: 600; }
        QPushButton[primary="true"]:hover { background: %7; }
        QPushButton[primary="true"]:focus { border: 2px solid %1; }
        QPushButton[primary="true"]:disabled { background: %3; border-color: %3; color: %6; }
        QTabWidget::pane { border: none; border-top: 1px solid %3; background: %2; }
        QTabBar::tab { background: transparent; color: %6; padding: 7px 14px;
                       border-bottom: 2px solid transparent; }
        QTabBar::tab:selected { color: %1; border-bottom: 2px solid %4; }
        QTabBar::tab:focus { color: %4; }
        QHeaderView { background: %2; }
        QHeaderView::section { background: %2; color: %6; border: none;
                               border-bottom: 1px solid %3; padding: 4px 6px; }
        QTableView { background: %2; border: none; gridline-color: transparent; }
        QTableView::item { padding: 0 4px; }
        QTableView::indicator, QCheckBox::indicator { width: 13px; height: 13px; border: 1px solid %6;
                                border-radius: 3px; background: %2; margin-right: 3px; }
        QTableView::indicator:checked, QCheckBox::indicator:checked { background: %4; border-color: %4;
                                        image: url(:/icons/check.png); }
        QCheckBox:focus { color: %4; }
        QSplitter::handle { background: %3; }
        QStatusBar { background: %2; border-top: 1px solid %3; }
        QStatusBar::item { border: none; }
        QLabel[muted="true"] { color: %6; }
        QLabel[error="true"] { color: %8; }
        QLabel[heading="true"] { font-size: 15pt; font-weight: 600; }
        #panel, #graphPage { background: %2; }
    )")
        .arg(theme.text.name(), theme.panel.name(), theme.border.name(), theme.accent.name(),
             theme.grid.name(), theme.muted.name(), theme.fill.darker(115).name(),
             theme.badText.name(), theme.fill.name());
}

bool systemIsDark() {
    return QGuiApplication::styleHints()->colorScheme() == Qt::ColorScheme::Dark;
}

} // namespace

const Theme& Theme::current() {
    return activeTheme();
}

void applyTheme(QApplication& app, ThemeChoice choice) {
    // The scheme first: with System the answer of the operating system is wanted, and the title
    // bar of the window follows the scheme too.
    QStyleHints* const hints = QGuiApplication::styleHints();
    switch (choice) {
    case ThemeChoice::System:
        hints->unsetColorScheme();
        break;
    case ThemeChoice::Light:
        hints->setColorScheme(Qt::ColorScheme::Light);
        break;
    case ThemeChoice::Dark:
        hints->setColorScheme(Qt::ColorScheme::Dark);
        break;
    }
    applyColors(app,
                choice == ThemeChoice::Dark || (choice == ThemeChoice::System && systemIsDark()));
}

void applyColors(QApplication& app, bool dark) {
    activeTheme() = makeTheme(dark);
    if (app.style()->name() != QLatin1String("fusion")) {
        QApplication::setStyle(QStyleFactory::create(QStringLiteral("Fusion")));
    }
    QApplication::setPalette(paletteOf(activeTheme()));
    app.setStyleSheet(styleSheetOf(activeTheme()));
}

} // namespace ds
