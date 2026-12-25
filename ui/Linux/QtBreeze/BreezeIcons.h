#pragma once

#include <QColor>
#include <QIcon>
#include <QPainter>
#include <QPixmap>
#include <QSvgRenderer>

#include <QByteArray>
#include <QString>

namespace BurnMail::QtBreeze {

// Crisp 1px-stroke KDE Breeze symbolic icons rendered via Qt6::Svg at any HiDPI scale,
// plus the official BurnMail flame-envelope brand emblem!
inline QIcon MakeBreezeSvgIcon(const QString& inner_svg, const QColor& color, int size = 18) {
    QString svg = QStringLiteral(
        "<svg xmlns='http://www.w3.org/2000/svg' viewBox='0 0 22 22' width='%1' height='%1'>"
        "<g fill='none' stroke='%2' stroke-width='1.35' stroke-linecap='round' stroke-linejoin='round'>%3</g>"
        "</svg>").arg(size).arg(color.name(), inner_svg);

    QIcon icon;
    for (int dpr : {1, 2}) {
        QPixmap pm(size * dpr, size * dpr);
        pm.fill(Qt::transparent);
        pm.setDevicePixelRatio(dpr);
        QPainter p(&pm);
        QSvgRenderer renderer(svg.toUtf8());
        renderer.render(&p, QRectF(0, 0, size, size));
        icon.addPixmap(pm);
    }
    return icon;
}

inline QIcon MakeBurnMailLogoIcon(int size = 24) {
    static const QByteArray kLogoSvg = R"SVG(
<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 256 256">
  <defs>
    <linearGradient id="b" x1="0" y1="0" x2="0" y2="1"><stop offset="0" stop-color="#9A1E3F"/><stop offset="1" stop-color="#5A0F2E"/></linearGradient>
    <linearGradient id="p" x1="0" y1="0" x2="0.35" y2="1"><stop offset="0" stop-color="#FF7B47"/><stop offset="1" stop-color="#E2304F"/></linearGradient>
    <linearGradient id="f" x1="0" y1="1" x2="0" y2="0"><stop offset="0" stop-color="#FF4A1C"/><stop offset="0.55" stop-color="#FF8A1F"/><stop offset="1" stop-color="#FFC23D"/></linearGradient>
    <linearGradient id="i" x1="0" y1="1" x2="0" y2="0"><stop offset="0" stop-color="#FFD54A"/><stop offset="1" stop-color="#FFF7D1"/></linearGradient>
  </defs>
  <path d="M46 112 L128 56 L210 112 Z" fill="url(#b)" stroke="url(#b)" stroke-width="12" stroke-linejoin="round"/>
  <rect x="36" y="100" width="184" height="124" rx="22" fill="url(#b)"/>
  <path fill="url(#f)" d="M128 196 C 84 196 66 160 74 128 C 80 104 98 92 102 66 C 104 54 102 44 98 34 C 124 44 140 66 140 90 C 148 82 152 70 150 58 C 176 80 190 112 184 144 C 178 176 156 196 128 196 Z"/>
  <path fill="url(#i)" d="M128 196 C 102 196 92 174 98 154 C 102 140 114 132 116 114 C 132 124 140 138 138 152 C 146 148 150 140 150 132 C 162 146 164 170 154 184 C 148 192 138 196 128 196 Z"/>
  <path fill="url(#p)" d="M36 130 L128 182 L220 130 L220 202 Q220 224 198 224 L58 224 Q36 224 36 202 Z"/>
  <path d="M38 131 L128 182 L218 131" fill="none" stroke="#FFFFFF" stroke-opacity="0.45" stroke-width="4" stroke-linecap="round" stroke-linejoin="round"/>
</svg>
)SVG";

    QIcon icon;
    for (int dpr : {1, 2}) {
        QPixmap pm(size * dpr, size * dpr);
        pm.fill(Qt::transparent);
        pm.setDevicePixelRatio(dpr);
        QPainter p(&pm);
        QSvgRenderer renderer(kLogoSvg);
        renderer.render(&p, QRectF(0, 0, size, size));
        icon.addPixmap(pm);
    }
    return icon;
}

namespace BreezeSvg {
inline const QString Compose   = QStringLiteral("<path d='M4 17.5V14.8L14.2 4.6a1.4 1.4 0 0 1 2 0l1.2 1.2a1.4 1.4 0 0 1 0 2L7.2 18H4z'/><path d='M12.6 6.2l3.2 3.2'/>");
inline const QString Sync      = QStringLiteral("<path d='M17.5 11a6.5 6.5 0 1 1-1.6-4.3'/><path d='M17.5 4.2v3.3h-3.3'/>");
inline const QString Reply     = QStringLiteral("<path d='M9 6.5L4.5 11 9 15.5'/><path d='M5 11h7.5a5 5 0 0 1 5 5v1'/>");
inline const QString MailOpen  = QStringLiteral("<path d='M3.5 9.2L11 4l7.5 5.2V17a1 1 0 0 1-1 1h-13a1 1 0 0 1-1-1z'/><path d='M3.5 9.2L11 13.8l7.5-4.6'/>");
inline const QString MailClose = QStringLiteral("<rect x='3.5' y='5.5' width='15' height='11' rx='1'/><path d='M3.8 6.2L11 11.8l7.2-5.6'/>");
inline const QString StarOff   = QStringLiteral("<path d='M11 3.6l2.2 4.6 5.1.7-3.7 3.5.9 5-4.5-2.4-4.5 2.4.9-5-3.7-3.5 5.1-.7z'/>");
inline const QString StarOn    = QStringLiteral("<path fill='#F6B400' stroke='#D99A00' d='M11 3.6l2.2 4.6 5.1.7-3.7 3.5.9 5-4.5-2.4-4.5 2.4.9-5-3.7-3.5 5.1-.7z'/>");
inline const QString Folder    = QStringLiteral("<path d='M3.5 6.5h5.2l1.8 2h8a1 1 0 0 1 1 1v7.2a1 1 0 0 1-1 1h-15a1 1 0 0 1-1-1v-9.2a1 1 0 0 1 1-1z'/>");
inline const QString Inbox     = QStringLiteral("<path d='M4 5.5h14l1.2 7.5v4a1 1 0 0 1-1 1H3.8a1 1 0 0 1-1-1v-4z'/><path d='M3.2 13h4.5l1.4 2h3.8l1.4-2h4.5'/>");
inline const QString Sent      = QStringLiteral("<path d='M18.5 4.5L3.8 10.6l5.4 2.1 2.1 5.4z'/><path d='M9.2 12.7l9.3-8.2'/>");
inline const QString Trash     = QStringLiteral("<path d='M5 6.5h12M8.5 6.5V4.8h5v1.7M6.5 6.5l.8 11.2a1 1 0 0 0 1 .9h5.4a1 1 0 0 0 1-.9l.8-11.2M9.5 9.8v5.5M12.5 9.8v5.5'/>");
inline const QString Archive   = QStringLiteral("<rect x='3.5' y='4.5' width='15' height='3.5' rx='0.8'/><path d='M4.8 8v8.8a1 1 0 0 0 1 1h10.4a1 1 0 0 0 1-1V8M9 11.5h4'/>");
inline const QString Junk      = QStringLiteral("<path d='M11 4.2L18.5 17.2H3.5z'/><path d='M11 9.2v3.6M11 15v.2'/>");
inline const QString Settings  = QStringLiteral("<circle cx='11' cy='11' r='2.8'/><path d='M11 3.8v2M11 16.2v2M3.8 11h2M16.2 11h2M5.9 5.9l1.4 1.4M14.7 14.7l1.4 1.4M16.1 5.9l-1.4 1.4M7.3 14.7l-1.4 1.4'/>");
inline const QString Moon      = QStringLiteral("<path d='M15.8 13.8A6.2 6.2 0 0 1 8.2 6.2a6.4 6.4 0 1 0 7.6 7.6z'/>");
inline const QString Sun       = QStringLiteral("<circle cx='11' cy='11' r='3.2'/><path d='M11 3.6v1.8M11 16.6v1.8M3.6 11h1.8M16.6 11h1.8M5.8 5.8l1.3 1.3M14.9 14.9l1.3 1.3M16.2 5.8l-1.3 1.3M7.1 14.9l-1.3 1.3'/>");
inline const QString AllMail   = QStringLiteral("<rect x='3.5' y='4.5' width='15' height='13' rx='1'/><path d='M3.8 6l7.2 5.2L18.2 6M3.5 14h15'/>");
} // namespace BreezeSvg

} // namespace BurnMail::QtBreeze
