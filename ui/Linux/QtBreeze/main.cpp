#include "BreezeWindow.h"

#include <QApplication>
#include <QSettings>

int main(int argc, char** argv) {
    QApplication app(argc, argv);
    app.setApplicationName(QStringLiteral("BurnMail"));
    app.setOrganizationName(QStringLiteral("BurnMail"));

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
    win.show();
    return app.exec();
}
