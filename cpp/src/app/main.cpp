#include <QApplication>
#include <QString>

#include "core/app_info.h"
#include "ui/main_window.h"

int main(int argc, char* argv[]) {
    QApplication app(argc, argv);
    QApplication::setApplicationName(QStringLiteral("fileEm"));
    QApplication::setApplicationVersion(QString::fromUtf8(fileem::app_info::version().data(),
                                                          static_cast<qsizetype>(fileem::app_info::version().size())));
    QGuiApplication::setDesktopFileName(QString::fromUtf8(fileem::app_info::app_id().data(),
                                                          static_cast<qsizetype>(fileem::app_info::app_id().size())));

    fileem::ui::MainWindow window;
    window.show();
    return QApplication::exec();
}
