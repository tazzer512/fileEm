#include "ui/app_setup.h"

#include <QApplication>
#include <QString>

#include "core/app_info.h"
#include "ui/themes.h"

#ifdef FILEEM_WAYLAND_DECORATION
#include <QtPlugin>
Q_IMPORT_PLUGIN(FileemDecorationPlugin)  // ui/wayland_decoration
#endif

namespace fileem::ui {

namespace {
QString qs(std::string_view s) {
    return QString::fromUtf8(s.data(), static_cast<qsizetype>(s.size()));
}
}  // namespace

bool own_title_bar_built() {
#ifdef FILEEM_WAYLAND_DECORATION
    return true;
#else
    return false;
#endif
}

void use_own_title_bar() {
    // Qt reads it each time it gives a window its title bar; a decoration the user asks for by name is kept
    if (own_title_bar_built() && qEnvironmentVariableIsEmpty("QT_WAYLAND_DECORATION")) {
        qputenv("QT_WAYLAND_DECORATION", "fileem");
    }
}

void setup_application() {
    QApplication::setApplicationName(QStringLiteral("fileEm"));
    QApplication::setApplicationVersion(qs(app_info::version()));
    QGuiApplication::setDesktopFileName(qs(app_info::app_id()));
    themes::set_application_icon();
    use_own_title_bar();
}

}  // namespace fileem::ui
