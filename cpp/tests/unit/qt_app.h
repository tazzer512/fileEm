#pragma once
// The one QApplication (widgets and clipboard) of the unit-test process (offscreen: never the system clipboard or
// display). Tests that need Qt (the clipboard glue, image plugins) call it; they carry the [qt] tag.
#include <QApplication>
#include <QTextDocument>

namespace fileem::testing {

inline QGuiApplication& qt_app() {
    qputenv("QT_QPA_PLATFORM", "offscreen");
    static int argc = 1;
    static char name[] = "fileem_unit_tests";
    static char* argv[] = {name, nullptr};
    // never destroyed: a QApplication destroyed during static destruction removes the application fonts (the icon
    // font) after Qt's thread storage is gone, which crashes the exit
    static QApplication* app = new QApplication(argc, argv);
    return *app;
}

/// What a tooltip shows: Qt renders it as rich text when it looks like HTML (QToolTip's QLabel, Qt::AutoText).
inline QString tooltip_shows(const QString& tip) {
    if (!Qt::mightBeRichText(tip)) {
        return tip;
    }
    QTextDocument doc;
    doc.setHtml(tip);
    return doc.toPlainText();
}

}  // namespace fileem::testing
