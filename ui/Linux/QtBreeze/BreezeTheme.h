#pragma once

#include <QApplication>
#include <QColor>
#include <QPalette>
#include <QString>
#include <QStyleFactory>

#include <algorithm>

namespace BurnMail::QtBreeze {

struct BreezeAccent {
    const char* name;
    const char* hex;
    const char* hover_hex;
};

inline constexpr BreezeAccent kBreezeAccents[] = {
    { "Plasma Blue",    "#3DAEE9", "#2980B9" },
    { "KDE Teal",       "#1ABC9C", "#16A085" },
    { "Breeze Indigo",  "#5E6CE6", "#4856CC" },
    { "Kirigami Violet","#9B59B6", "#8E44AD" },
    { "Oxygen Coral",   "#E95420", "#C84214" },
    { "Breeze Amber",   "#F67400", "#DA6300" }
};
inline constexpr int kBreezeAccentCount = static_cast<int>(sizeof(kBreezeAccents) / sizeof(kBreezeAccents[0]));

struct BreezePaletteColors {
    QColor window_bg;
    QColor header_bg;
    QColor view_bg;
    QColor alt_bg;
    QColor border;
    QColor text;
    QColor muted;
    QColor accent;
    QColor accent_hover;
    QColor hover_tint;
    QColor selected_tint;
    bool   dark = false;
};

inline BreezePaletteColors MakeBreezeColors(bool dark, int accent_idx) {
    const auto& ac = kBreezeAccents[std::clamp(accent_idx, 0, kBreezeAccentCount - 1)];
    QColor accent(ac.hex);
    QColor accent_hover(ac.hover_hex);
    QColor hover_tint = accent;
    hover_tint.setAlpha(dark ? 38 : 30);
    QColor sel_tint = accent;
    sel_tint.setAlpha(dark ? 66 : 46);

    if (dark) {
        return {
            QColor("#2A2E32"), // KDE Breeze Dark WindowBackground
            QColor("#31363B"), // KDE Plasma 6 Header Area Dark
            QColor("#1B1E20"), // Breeze Dark ViewBackground
            QColor("#232629"), // Breeze Dark Alternate
            QColor("#4D5359"), // Breeze Dark Separator / Frame
            QColor("#EFF0F1"), // Breeze Dark NormalText
            QColor("#9BA3AB"), // Breeze Dark InactiveText
            accent, accent_hover, hover_tint, sel_tint, true
        };
    }
    return {
        QColor("#EFF0F1"), // KDE Breeze Light WindowBackground
        QColor("#E3E5E7"), // KDE Plasma 6 Header Area Light
        QColor("#FCFCFC"), // Breeze Light ViewBackground
        QColor("#F6F7F8"), // Breeze Light Alternate
        QColor("#BCC0C4"), // Breeze Light Separator / Frame
        QColor("#232629"), // Breeze Light NormalText
        QColor("#6E7780"), // Breeze Light InactiveText
        accent, accent_hover, hover_tint, sel_tint, false
    };
}

inline void ApplyKdeBreezeStyle(QApplication& app, bool dark, int accent_idx) {
    // Prefer native KDE Breeze QStyle on Plasma Linux; fallback to Fusion + Breeze palette/QSS elsewhere
    if (QStyleFactory::keys().contains(QStringLiteral("breeze"), Qt::CaseInsensitive)) {
        app.setStyle(QStringLiteral("breeze"));
    } else {
        app.setStyle(QStringLiteral("Fusion"));
    }

    const auto c = MakeBreezeColors(dark, accent_idx);

    QPalette pal;
    pal.setColor(QPalette::Window,          c.window_bg);
    pal.setColor(QPalette::WindowText,      c.text);
    pal.setColor(QPalette::Base,            c.view_bg);
    pal.setColor(QPalette::AlternateBase,   c.alt_bg);
    pal.setColor(QPalette::ToolTipBase,     c.view_bg);
    pal.setColor(QPalette::ToolTipText,     c.text);
    pal.setColor(QPalette::Text,            c.text);
    pal.setColor(QPalette::PlaceholderText, c.muted);
    pal.setColor(QPalette::Button,          c.window_bg);
    pal.setColor(QPalette::ButtonText,      c.text);
    pal.setColor(QPalette::Highlight,       c.accent);
    pal.setColor(QPalette::HighlightedText, QColor("#FFFFFF"));
    pal.setColor(QPalette::Link,            c.accent);
    pal.setColor(QPalette::Mid,             c.border);
    app.setPalette(pal);

    // Authentic KDE Plasma 6 Breeze QSS: 4px radius, 1px hairline borders, Plasma Blue hover/focus rings!
    QString qss = QStringLiteral(R"(
        QMainWindow, QDialog {
            background-color: %1;
            color: %6;
        }
        QWidget#BreezeHeaderBar {
            background: qlineargradient(x1:0, y1:0, x2:0, y2:1, stop:0 %2, stop:1 %1);
            border-bottom: 1px solid %5;
        }
        QSplitter::handle {
            background-color: %5;
        }
        QSplitter::handle:hover {
            background-color: %8;
        }
        QToolButton, QPushButton {
            background-color: transparent;
            color: %6;
            border: 1px solid transparent;
            border-radius: 4px;
            padding: 5px 10px;
            font-size: 13px;
        }
        QToolButton:hover, QPushButton:hover {
            background-color: %10;
            border: 1px solid %8;
        }
        QToolButton:pressed, QPushButton:pressed {
            background-color: %11;
            border: 1px solid %8;
        }
        QToolButton:disabled, QPushButton:disabled {
            color: %7;
            background-color: transparent;
            border-color: transparent;
        }
        QPushButton[breezePrimary="true"] {
            background-color: %8;
            color: #FFFFFF;
            border: 1px solid %9;
            font-weight: 600;
            padding: 6px 14px;
        }
        QPushButton[breezePrimary="true"]:hover {
            background-color: %9;
        }
        QPushButton[breezeFlat="false"] {
            background-color: %3;
            border: 1px solid %5;
        }
        QPushButton[breezeFlat="false"]:hover {
            border: 1px solid %8;
            background-color: %10;
        }
        QPushButton[breezeChecked="true"] {
            background-color: %11;
            border: 1px solid %8;
            color: %6;
            font-weight: 600;
        }
        QLineEdit, QPlainTextEdit, QComboBox {
            background-color: %3;
            color: %6;
            border: 1px solid %5;
            border-radius: 4px;
            padding: 5px 8px;
            selection-background-color: %8;
            selection-color: #FFFFFF;
        }
        QLineEdit:hover, QPlainTextEdit:hover, QComboBox:hover,
        QLineEdit:focus, QPlainTextEdit:focus, QComboBox:focus {
            border: 1px solid %8;
        }
        QTreeWidget#BreezeNavTree {
            background-color: %1;
            border: none;
            outline: none;
            padding: 4px 6px;
            show-decoration-selected: 1;
        }
        QTreeWidget#BreezeNavTree::branch {
            width: 0px;
            background: transparent;
            border: none;
            image: none;
        }
        QTreeWidget#BreezeNavTree::item {
            height: 30px;
            padding: 0px 8px;
            margin: 1px 0px;
            border-radius: 4px;
            border: 1px solid transparent;
        }
        QTreeWidget#BreezeNavTree::item:hover {
            background-color: %10;
            border: 1px solid %8;
        }
        QTreeWidget#BreezeNavTree::item:selected {
            background-color: %11;
            border: 1px solid %8;
            color: %6;
            font-weight: 600;
        }
        QTreeWidget#BreezeNavTree::item:disabled,
        QTreeWidget#BreezeNavTree::item:disabled:hover {
            background-color: transparent;
            border: 1px solid transparent;
            color: %7;
            padding-top: 6px;
        }
        QListWidget#BreezeMsgList {
            background-color: %3;
            border: none;
            outline: none;
        }
        QProgressBar {
            background-color: %4;
            border: none;
            border-radius: 2px;
            max-height: 4px;
        }
        QProgressBar::chunk {
            background-color: %8;
            border-radius: 2px;
        }
        QScrollBar:vertical {
            background: transparent;
            width: 10px;
            margin: 2px;
        }
        QScrollBar::handle:vertical {
            background: %5;
            min-height: 28px;
            border-radius: 3px;
        }
        QScrollBar::handle:vertical:hover {
            background: %8;
        }
        QScrollBar::add-line:vertical, QScrollBar::sub-line:vertical {
            height: 0px;
        }
        QStatusBar {
            background-color: %1;
            border-top: 1px solid %5;
            color: %7;
            font-size: 12px;
        }
    )").arg(
        c.window_bg.name(),     // %1
        c.header_bg.name(),     // %2
        c.view_bg.name(),       // %3
        c.alt_bg.name(),        // %4
        c.border.name(),        // %5
        c.text.name(),          // %6
        c.muted.name(),         // %7
        c.accent.name(),        // %8
        c.accent_hover.name(),  // %9
        c.hover_tint.name(QColor::HexArgb),    // %10
        c.selected_tint.name(QColor::HexArgb)  // %11
    );

    app.setStyleSheet(qss);
}

} // namespace BurnMail::QtBreeze
