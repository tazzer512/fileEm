#include <QApplication>
#include <QCommandLineParser>
#include <QString>
#include <QTemporaryDir>
#include <cstdlib>

#include "core/app_info.h"
#include "ui/main_window.h"
#include "ui/snapshot.h"
#include "ui/termination.h"

int main(int argc, char* argv[]) {
    QApplication app(argc, argv);
    QApplication::setApplicationName(QStringLiteral("fileEm"));
    QApplication::setApplicationVersion(QString::fromUtf8(fileem::app_info::version().data(),
                                                          static_cast<qsizetype>(fileem::app_info::version().size())));
    QGuiApplication::setDesktopFileName(QString::fromUtf8(fileem::app_info::app_id().data(),
                                                          static_cast<qsizetype>(fileem::app_info::app_id().size())));

    QCommandLineParser parser;
    parser.setApplicationDescription(QStringLiteral("fileEm: a file explorer"));
    parser.addHelpOption();
    parser.addVersionOption();
    const QCommandLineOption snapshot(
        QStringLiteral("snapshot"),
        QStringLiteral("Render the window to <file>-light.png and <file>-dark.png and exit."), QStringLiteral("file"));
    parser.addOption(snapshot);
    parser.process(app);

    // A snapshot never touches the user's own session: it gets an empty temporary config folder.
    QTemporaryDir snapshot_config;
    if (parser.isSet(snapshot)) {
        if (!snapshot_config.isValid()) {
            return 1;
        }
        qputenv("FILEEM_CONFIG_DIR", snapshot_config.path().toLocal8Bit());
    }
    // The user's own session (FILEEM_CONFIG_DIR, else the platform's config folder) decides what shows.
    fileem::ui::MainWindow window;
    if (parser.isSet(snapshot)) {
        return fileem::ui::render_snapshots(window, parser.value(snapshot));
    }
    fileem::ui::TerminationHandler termination(window);  // SIGTERM and friends end the app the clean way
    window.show();
    const int code = QApplication::exec();
    if (window.operations_abandoned()) {
        // An operation is stuck (a kernel read on a failing drive) and ~MainWindow would join its thread
        // forever. The session is saved and a half-written copy is only ever a hidden .fileem-*.part
        // file, so end the process like Java does (daemon operation threads, Platform.exit()).
        // Skipped with the destructors: the clipboard manager does not get fileEm's clipboard (files
        // cut or copied and not pasted yet vanish); see CPP.md.
        window.prepare_abandon();
        std::quick_exit(code);
    }
    return code;
}
