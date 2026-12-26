#include "BreezeAppIcon.h"
#include "BreezeWindow.h"

#include <QApplication>
#include <QIcon>
#include <QPainter>
#include <QPixmap>
#include <QSettings>
#include <QSvgRenderer>

namespace {

QIcon BuildBurnMailBreezeIcon() {
    QIcon icon;
    QByteArray svg_bytes(BurnMail::Breeze::kBurnMailBreezeIconSvg);
    QSvgRenderer renderer(svg_bytes);
    if (!renderer.isValid()) return icon;
    for (int sz : {16, 24, 32, 48, 64, 128, 256}) {
        QPixmap pm(sz, sz);
        pm.fill(Qt::transparent);
        QPainter p(&pm);
        p.setRenderHint(QPainter::Antialiasing, true);
        p.setRenderHint(QPainter::SmoothPixmapTransform, true);
        renderer.render(&p, QRectF(0, 0, sz, sz));
        p.end();
        icon.addPixmap(pm);
    }
    return icon;
}

} // namespace

int main(int argc, char** argv) {
    QApplication app(argc, argv);
    app.setApplicationName(QStringLiteral("BurnMail"));
    app.setOrganizationName(QStringLiteral("BurnMail"));

    QIcon app_icon = BuildBurnMailBreezeIcon();
    if (!app_icon.isNull()) {
        app.setWindowIcon(app_icon);
    }

    // Allow optional --dark / --light CLI override for quick testing
    QSettings st(QStringLiteral("BurnMail"), QStringLiteral("QtBreeze"));
    for (int i = 1; i < argc; ++i) {
        if (QString::fromLocal8Bit(argv[i]) == QStringLiteral("--dark")) {
            st.setValue(QStringLiteral("darkMode"), true);
        } else if (QString::fromLocal8Bit(argv[i]) == QStringLiteral("--light")) {
            st.setValue(QStringLiteral("darkMode"), false);
        }
    }

    BurnMail::QtBreeze::BreezeWindow win;
    if (!app_icon.isNull()) {
        win.setWindowIcon(app_icon);
    }
    win.show();
    return app.exec();
}
