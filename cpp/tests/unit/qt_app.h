#pragma once
// The one QApplication (widgets and clipboard) of the unit-test process (offscreen: never the system clipboard or
// display). Tests that need Qt (the clipboard glue, image plugins) call it; they carry the [qt] tag.
#include <QApplication>
#include <QTextDocument>

#include "platform/recent_system.h"
#include "ui/audio_view.h"

namespace fileem::testing {

inline QGuiApplication& qt_app() {
    // FILEEM_TEST_QPA picks another platform for tests run by hand on a real display (the [.gpu] 3D view check)
    qputenv("QT_QPA_PLATFORM", qEnvironmentVariable("FILEEM_TEST_QPA", QStringLiteral("offscreen")).toUtf8());
    static int argc = 1;
    static char name[] = "fileem_unit_tests";
    static char* argv[] = {name, nullptr};
    // never destroyed: a QApplication destroyed during static destruction removes the application fonts (the icon
    // font) after Qt's thread storage is gone, which crashes the exit
    static QApplication* app = new QApplication(argc, argv);
    // the tree's Recent files never read the user's real desktop list (a test gives its own)
    static const bool no_desktop_recent = [] {
        platform::recent_system::set_reader_for_tests([] { return std::vector<RecentEntry>{}; });
        return true;
    }();
    (void)no_desktop_recent;
    // the preview's music player makes no sound and needs no sound device (C++ only)
    ui::AudioView::set_silent_for_tests(true);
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
