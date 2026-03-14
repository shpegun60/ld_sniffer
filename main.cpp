#include "mainwindow.h"
#include "ldsnifferproxy.h"

#include <QApplication>
#include <QCoreApplication>
#include <QStyleFactory>

int main(int argc, char *argv[])
{
    if (argc > 1) {
        QCoreApplication app(argc, argv);
        QCoreApplication::setApplicationName(QStringLiteral("ld_sniffer"));
        QCoreApplication::setOrganizationName(QStringLiteral("gnu-tools-for-stm32"));
        QCoreApplication::setApplicationVersion(QString::fromLatin1(LDSNIFFER_APP_VERSION));
        return LdSnifferProxy::runInvocation(QCoreApplication::arguments());
    }

    QApplication app(argc, argv);
    QCoreApplication::setApplicationName(QStringLiteral("ld_sniffer"));
    QCoreApplication::setOrganizationName(QStringLiteral("gnu-tools-for-stm32"));
    QCoreApplication::setApplicationVersion(QString::fromLatin1(LDSNIFFER_APP_VERSION));
    if (QStyleFactory::keys().contains(QStringLiteral("modernwindows"), Qt::CaseInsensitive))
        app.setStyle(QStringLiteral("modernwindows"));

    MainWindow w;
    w.show();
    return app.exec();
}
