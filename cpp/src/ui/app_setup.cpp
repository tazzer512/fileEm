#include "ui/app_setup.h"

#include <QApplication>
#include <QString>

#include "core/app_info.h"
#include "ui/themes.h"

namespace fileem::ui {

namespace {
QString qs(std::string_view s) {
    return QString::fromUtf8(s.data(), static_cast<qsizetype>(s.size()));
}
}  // namespace

void setup_application() {
    QApplication::setApplicationName(QStringLiteral("fileEm"));
    QApplication::setApplicationVersion(qs(app_info::version()));
    QGuiApplication::setDesktopFileName(qs(app_info::app_id()));
    QApplication::setWindowIcon(themes::app_icon());
}

}  // namespace fileem::ui
