#pragma once
// The one QGuiApplication of the unit-test process (offscreen: never the system clipboard or display).
// Tests that need Qt (the clipboard glue, image plugins) call it; they carry the [qt] tag.
#include <QGuiApplication>

namespace fileem::testing {

inline QGuiApplication& qt_app() {
    qputenv("QT_QPA_PLATFORM", "offscreen");
    static int argc = 1;
    static char name[] = "fileem_unit_tests";
    static char* argv[] = {name, nullptr};
    static QGuiApplication app(argc, argv);
    return app;
}

}  // namespace fileem::testing
