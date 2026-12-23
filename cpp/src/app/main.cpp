#include <QApplication>
#include <QCommandLineParser>
#include <QString>
#include <QTemporaryDir>
#include <chrono>
#include <cstdlib>
#include <optional>

#include "core/os.h"
#include "ui/app_setup.h"
#include "ui/hang_log.h"
#include "ui/main_window.h"
#include "ui/media_player.h"
#include "ui/snapshot.h"
#include "ui/termination.h"

int main(int argc, char* argv[]) {
    QApplication app(argc, argv);
    fileem::ui::setup_application();  // name, version, the desktop file name (Wayland app id), the icon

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
    // Where the window is stuck, when it is: also while it is made and taken down.
    std::optional<fileem::ui::HangLog> hangs;
    if (!parser.isSet(snapshot)) {
        hangs.emplace(fileem::os::config_dir() / "hangs.log");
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
        // file, so end the process without waiting for the operation threads.
        // Skipped with the destructors: the clipboard manager does not get fileEm's clipboard (files
        // cut or copied and not pasted yet vanish); see CPP.md.
        window.prepare_abandon();
        std::quick_exit(code);
    }
    if (!fileem::ui::media::settled(std::chrono::seconds(2))) {
        // a player is stuck opening a file on a drive that doesn't answer, and QApplication's destructor would wait for it
        window.prepare_abandon();
        std::quick_exit(code);
    }
    return code;
}
