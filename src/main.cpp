#include "dashboardwindow.h"
#include <QApplication>
#include <QStyleFactory>

int main(int argc, char *argv[])
{
    QApplication app(argc, argv);
    app.setStyle(QStyleFactory::create(QStringLiteral("Fusion")));
    app.setApplicationName(QStringLiteral("动力电池及管理系统调试软件"));
    DashboardWindow window;
    window.show();
    return app.exec();
}
