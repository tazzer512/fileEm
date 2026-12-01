// Steps of the packaging scenarios of platform/clipboard_and_packaging.feature (M16): the launcher entry and app id, the
// icons, what the self-contained folder carries, that the app starts from it, and the per-user install. The folder is
// this build's install component `fileem` (`cmake --install`), made once per run in a temp folder.
#include <QCoreApplication>
#include <QDir>
#include <QGuiApplication>
#include <QImage>
#include <QProcess>
#include <QProcessEnvironment>
#include <QTemporaryDir>
#include <filesystem>
#include <fstream>
#include <memory>
#include <regex>
#include <sstream>
#include <stdexcept>
#include <string>

#include "core/app_info.h"
#include "core/os.h"
#include "ui/app_setup.h"
#include "ui_common.h"

namespace {

namespace fs = std::filesystem;
using fileem::bdd::StepArgs;
using fileem::bdd::World;
using namespace fileem::bdd::ui_steps;

const fs::path kRepo = FILEEM_REPO_ROOT;
const fs::path kCpp = kRepo / "cpp";

std::string read(const fs::path& p) {
    std::ifstream in(p, std::ios::binary);
    expect(static_cast<bool>(in), "cannot read " + p.string());
    std::ostringstream out;
    out << in.rdbuf();
    return out.str();
}

/// `key=value` of a .desktop file.
std::string desktop_entry(const std::string& text, const std::string& key) {
    std::smatch m;
    expect(std::regex_search(text, m, std::regex("(^|\n)" + key + "=([^\n]*)")), "no " + key + " in the entry");
    return m[2].str();
}

bool windows() {
#ifdef _WIN32
    return true;
#else
    return false;
#endif
}

struct RunResult {
    int code = -1;
    std::string output;  // stdout and stderr
};

RunResult run(const QString& program, const QStringList& args, const QProcessEnvironment& env,
              int timeout_ms = 120000) {
    QProcess p;
    p.setProcessEnvironment(env);
    p.setProcessChannelMode(QProcess::MergedChannels);
    p.start(program, args);
    RunResult r;
    if (!p.waitForStarted(10000)) {
        r.output = "did not start: " + p.errorString().toStdString();
        return r;
    }
    if (!p.waitForFinished(timeout_ms)) {
        p.kill();
        p.waitForFinished(5000);
        r.output = "timed out";
        return r;
    }
    r.code = p.exitStatus() == QProcess::NormalExit ? p.exitCode() : -1;
    r.output = QString::fromLocal8Bit(p.readAll()).toStdString();
    return r;
}

/// The self-contained folder of this build (bin/fileem, its Qt and the plugins), installed once per run.
const fs::path& package() {
    static std::unique_ptr<QTemporaryDir> dir;
    static fs::path dist;
    if (dist.empty()) {
        dir = std::make_unique<QTemporaryDir>();
        expect(dir->isValid(), "no temp folder for the package");
        const fs::path target = fs::path(dir->path().toStdU16String()) / "dist";
        const RunResult r = run(QStringLiteral("cmake"),
                                {QStringLiteral("--install"), QString::fromStdU16String(fs::path(FILEEM_BUILD_DIR).u16string()),
                                 QStringLiteral("--component"), QStringLiteral("fileem"), QStringLiteral("--prefix"),
                                 QString::fromStdU16String(target.u16string())},
                                QProcessEnvironment::systemEnvironment(), 600000);
        expect(r.code == 0, "cmake --install failed:\n" + r.output);
        dist = target;
    }
    return dist;
}

fs::path packaged_app() {
    if (fileem::os::is_mac()) {
        return package() / "fileEm.app" / "Contents" / "MacOS" / "fileEm";
    }
    return package() / "bin" / (windows() ? "fileem.exe" : "fileem");
}

/// The words of a process's output that say a library or plugin was missing.
bool has_load_errors(const std::string& output) {
    static const std::regex bad(
        R"(cannot open shared object|error while loading shared libraries|Could not (load|find) the Qt platform plugin|Cannot load library|could not be loaded|Failed to load)",
        std::regex::icase);
    return std::regex_search(output, bad);
}

QProcessEnvironment headless_env(bool isolated) {
    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    env.insert(QStringLiteral("QT_QPA_PLATFORM"), QStringLiteral("offscreen"));
    if (isolated && fileem::os::is_mac()) {
        env.remove(QStringLiteral("QT_QPA_PLATFORM"));  // macdeployqt ships cocoa only (it starts without a window)
    }
    if (isolated) {  // the package's own Qt, nothing from the environment
        for (const char* var : {"LD_LIBRARY_PATH", "QT_PLUGIN_PATH", "QT_QPA_PLATFORM_PLUGIN_PATH"}) {
            env.remove(QString::fromLatin1(var));
        }
    }
    return env;
}

// ---- the launcher entry and the app id ----

const fileem::bdd::Step launcher_entry("the install script's .desktop entry has StartupWMClass {string}",
                                       [](World&, const StepArgs& a) {
                                           const fs::path dir = kCpp / "packaging" / "linux";
                                           const std::string entry = read(dir / (a.str(0) + ".desktop"));
                                           expect(desktop_entry(entry, "StartupWMClass") == a.str(0),
                                                  "StartupWMClass is " + desktop_entry(entry, "StartupWMClass"));
                                           expect(desktop_entry(entry, "Icon") == a.str(0), "the icon has another name");
                                           const std::string script = read(dir / "install.sh");
                                           expect(script.find("app_id=\"" + a.str(0) + "\"") != std::string::npos,
                                                  "install.sh doesn't name the entry after the app id");
                                       });

const fileem::bdd::Step app_id("the app sets its desktop file name / Wayland app id to {string}",
                               [](World&, const StepArgs& a) {
                                   expect(std::string(fileem::app_info::app_id()) == a.str(0),
                                          "the app id is " + std::string(fileem::app_info::app_id()));
                                   const QString before = QGuiApplication::desktopFileName();
                                   fileem::ui::setup_application();
                                   const std::string set = QGuiApplication::desktopFileName().toStdString();
                                   QGuiApplication::setDesktopFileName(before);
                                   expect(set == a.str(0), "the desktop file name is \"" + set + "\"");
                                   expect(read(kCpp / "src" / "app" / "main.cpp").find("setup_application()") !=
                                              std::string::npos,
                                          "main() doesn't call setup_application()");
                               });

// ---- icons ----

const fileem::bdd::Step icon_files("a non-empty PNG icon set exists for Linux and an .ico for Windows",
                                   [](World&, const StepArgs&) {
                                       for (int px : {16, 24, 32, 48, 64, 128, 256, 512}) {
                                           const fs::path p = kRepo / "src/main/resources/com/fileem/icons" /
                                                              ("fileem-" + std::to_string(px) + ".png");
                                           const QImage img(QString::fromStdU16String(p.u16string()));
                                           expect(img.width() == px && img.height() == px,
                                                  p.string() + " is not a " + std::to_string(px) + " px picture");
                                       }
                                       const std::string ico = read(kRepo / "src/packaging/fileem.ico");
                                       expect(ico.size() > 1000 && ico.compare(0, 4, std::string("\0\0\1\0", 4)) == 0,
                                              "src/packaging/fileem.ico is not an icon");
                                   });

const fileem::bdd::Step scripts_use_icons("the packaging scripts use them", [](World&, const StepArgs&) {
    const std::string pngs = "src/main/resources/com/fileem/icons/fileem-";
    for (const char* script : {"install.sh", "make-deb.sh"}) {
        expect(read(kCpp / "packaging/linux" / script).find(pngs) != std::string::npos,
               std::string(script) + " doesn't install the PNG icons");
    }
    expect(read(kCpp / "src/app/fileem.rc").find("src/packaging/fileem.ico") != std::string::npos,
           "the Windows executable's resources don't hold fileem.ico");
    expect(read(kCpp / "cmake/Packaging.cmake").find("src/packaging/fileem.ico") != std::string::npos,
           "the MSI has no icon");
});

// ---- what the package carries ----

/// On its own system the real package is checked; on the other one, what its build asks for.
const fileem::bdd::Step windows_plugins(
    "the Windows package holds the Qt platform plugin {string}, and the image format plugins it loads",
    [](World&, const StepArgs& a) {
        if (windows()) {
            // Qt's deploy script runs windeployqt with --plugindir plugins and writes bin/qt.conf
            const fs::path plugins = package() / "plugins";
            expect(fs::exists(package() / "bin" / "qt.conf"), "no bin/qt.conf");
            for (const std::string& f : {"platforms/" + a.str(0) + ".dll", std::string("platforms/qoffscreen.dll"),
                                         std::string("imageformats/qjpeg.dll"), std::string("imageformats/qgif.dll"),
                                         std::string("imageformats/qico.dll")}) {
                expect(fs::exists(plugins / f), "no plugins/" + f);
            }
            return;
        }
        // windeployqt (Qt's deploy script on Windows) deploys the platform plugin and the image formats
        const std::string cmake = read(kCpp / "src/app/CMakeLists.txt");
        expect(cmake.find("if(WIN32)\n    # windeployqt") != std::string::npos &&
                   cmake.find("qt_generate_deploy_app_script(TARGET fileem") != std::string::npos,
               "the Windows build doesn't deploy Qt with windeployqt");
    });

const fileem::bdd::Step linux_plugins(
    "the Linux package holds the {string} and {string} platform plugins and the image format plugins",
    [](World&, const StepArgs& a) {
        if (!fileem::os::is_linux()) {
            const std::string cmake = read(kCpp / "src/app/CMakeLists.txt");
            for (const std::string& p : {"platforms/libq" + a.str(0) + ".so", "platforms/libq" + a.str(1) + "-egl.so",
                                         std::string("imageformats/libqjpeg.so")}) {
                expect(cmake.find(p) != std::string::npos, "the Linux build doesn't package " + p);
            }
            if (fileem::os::is_mac()) {
                // and the package of this system, fileEm.app (macdeployqt: cocoa and the image formats in PlugIns)
                const fs::path plugins = package() / "fileEm.app" / "Contents" / "PlugIns";
                for (const char* f : {"platforms/libqcocoa.dylib", "imageformats/libqjpeg.dylib",
                                      "imageformats/libqgif.dylib", "imageformats/libqico.dylib"}) {
                    expect(fs::exists(plugins / f), std::string("no fileEm.app/Contents/PlugIns/") + f);
                }
                expect(fs::exists(package() / "fileEm.app" / "Contents" / "Frameworks" / "QtWidgets.framework"),
                       "no QtWidgets.framework in fileEm.app");
            }
            return;
        }
        const fs::path plugins = package() / "plugins";
        expect(fs::exists(plugins / "platforms" / ("libq" + a.str(0) + ".so")), "no platforms/libq" + a.str(0) + ".so");
        expect(fs::exists(plugins / "platforms" / ("libq" + a.str(1) + "-egl.so")) &&
                   fs::exists(plugins / "platforms" / ("libq" + a.str(1) + "-generic.so")),
               "no " + a.str(1) + " platform plugins");
        expect(fs::exists(plugins / "wayland-shell-integration" / "libxdg-shell.so"), "no xdg-shell for Wayland");
        for (const char* f : {"libqjpeg.so", "libqgif.so", "libqico.so", "libqsvg.so"}) {
            expect(fs::exists(plugins / "imageformats" / f), std::string("no imageformats/") + f);
        }
        for (const char* lib : {"libQt6XcbQpa.so.6", "libQt6WaylandClient.so.6", "libQt6Svg.so.6"}) {
            expect(fs::exists(package() / "lib" / lib), std::string("the plugins' ") + lib + " is missing");
        }
    });

const fileem::bdd::Step starts_everywhere(
    "the packaged app, the development build and the test runs all start without missing-library or plugin errors",
    [](World&, const StepArgs&) {
        const RunResult packaged =
            run(QString::fromStdU16String(packaged_app().u16string()), {QStringLiteral("--version")}, headless_env(true));
        expect(packaged.code == 0 && !has_load_errors(packaged.output),
               "the packaged app: exit " + std::to_string(packaged.code) + "\n" + packaged.output);
        expect(packaged.output.find(fileem::app_info::version()) != std::string::npos,
               "the packaged app's --version says: " + packaged.output);
        const fs::path dev = fileem::os::is_mac()
                                 ? fs::path(FILEEM_BUILD_DIR) / "src" / "app" / "fileEm.app" / "Contents" / "MacOS" / "fileEm"
                                 : fs::path(FILEEM_BUILD_DIR) / "src" / "app" / (windows() ? "fileem.exe" : "fileem");
        const RunResult development =
            run(QString::fromStdU16String(dev.u16string()), {QStringLiteral("--version")}, headless_env(false));
        expect(development.code == 0 && !has_load_errors(development.output),
               "the development build: exit " + std::to_string(development.code) + "\n" + development.output);
        // this run: the platform plugin loaded (the runner is a Qt GUI application on offscreen)
        expect(!QGuiApplication::platformName().isEmpty(), "the test run has no platform plugin");
        // positive control: the check sees a missing library
        expect(has_load_errors("fileem: error while loading shared libraries: libQt6Widgets.so.6"),
               "the error check sees nothing");
    });

// ---- the per-user install ----

struct InstallState {
    fs::path data;
    fs::path dist;
    fs::path config;
    RunResult last;
};

const fileem::bdd::Step install_runs("the install script runs with XDG_DATA_HOME in a temp folder",
                                     [](World& w, const StepArgs&) {
                                         InstallState& s = w.state<InstallState>();
                                         s.data = w.tmp() / "share";
                                         s.dist = w.tmp() / "dist";
                                         // a stand-in for the app folder: never the real build
                                         fs::create_directories(s.dist / "bin");
                                         fs::create_directories(s.dist / "lib");
                                         std::ofstream(s.dist / "bin" / "fileem") << "#!/bin/sh\necho stand-in\n";
                                         fs::permissions(s.dist / "bin" / "fileem", fs::perms::owner_all,
                                                         fs::perm_options::add);
                                         std::ofstream(s.dist / "lib" / "libQt6Core.so.6") << "lib";
                                         // the user's settings and the Java app's install, which stay
                                         s.config = w.home() / ".config" / "fileem";
                                         fs::create_directories(s.config);
                                         std::ofstream(s.config / "session.properties") << "dual=true\n";
                                         fs::create_directories(s.data / "fileem" / "app");
                                         QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
                                         env.insert(QStringLiteral("XDG_DATA_HOME"),
                                                    QString::fromStdString(s.data.string()));
                                         env.insert(QStringLiteral("FILEEM_DIST"),
                                                    QString::fromStdString(s.dist.string()));
                                         env.insert(QStringLiteral("HOME"), QString::fromStdString(w.home().string()));
                                         s.last = run(QStringLiteral("bash"),
                                                      {QString::fromStdString((kCpp / "packaging/linux/install.sh").string())},
                                                      env);
                                         expect(s.last.code == 0, "install.sh failed:\n" + s.last.output);
                                     });

const fileem::bdd::Step installed("the binary, the .desktop entry and the icons are installed there",
                                  [](World& w, const StepArgs&) {
                                      InstallState& s = w.state<InstallState>();
                                      const fs::path app = s.data / "fileem-cpp" / "bin" / "fileem";
                                      expect(read(app) == read(s.dist / "bin" / "fileem"), "the app was not copied");
                                      expect(fs::exists(s.data / "fileem-cpp" / "lib" / "libQt6Core.so.6"),
                                             "the libraries were not copied");
                                      const std::string id(fileem::app_info::app_id());
                                      const std::string entry = read(s.data / "applications" / (id + ".desktop"));
                                      expect(desktop_entry(entry, "Exec") == "\"" + app.string() + "\" %f",
                                             "Exec is " + desktop_entry(entry, "Exec"));
                                      expect(desktop_entry(entry, "StartupWMClass") == id, "the window class differs");
                                      for (int px : {16, 48, 512}) {
                                          const fs::path icon = s.data / "icons/hicolor" /
                                                                (std::to_string(px) + "x" + std::to_string(px)) / "apps" /
                                                                (id + ".png");
                                          expect(QImage(QString::fromStdString(icon.string())).width() == px,
                                                 icon.string() + " is missing");
                                      }
                                  });

const fileem::bdd::Step uninstalls("uninstalling removes them but keeps the settings", [](World& w, const StepArgs&) {
    InstallState& s = w.state<InstallState>();
    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    env.insert(QStringLiteral("XDG_DATA_HOME"), QString::fromStdString(s.data.string()));
    env.insert(QStringLiteral("HOME"), QString::fromStdString(w.home().string()));
    const RunResult r =
        run(QStringLiteral("bash"),
            {QString::fromStdString((kCpp / "packaging/linux/install.sh").string()), QStringLiteral("--uninstall")}, env);
    expect(r.code == 0, "install.sh --uninstall failed:\n" + r.output);
    const std::string id(fileem::app_info::app_id());
    expect(!fs::exists(s.data / "fileem-cpp"), "the app folder is still there");
    expect(!fs::exists(s.data / "applications" / (id + ".desktop")), "the launcher entry is still there");
    expect(!fs::exists(s.data / "icons/hicolor/48x48/apps" / (id + ".png")), "the icons are still there");
    expect(read(s.config / "session.properties") == "dual=true\n", "the settings changed");
    expect(fs::is_directory(s.data / "fileem" / "app"), "the Java app's install went too");
});

// ---- the runner's own fixture (runner_features/stub_milestones.feature): a milestone after the last ----

const fileem::bdd::Step after_last("a step of a milestone after the last one",
                                   [](World& w, const StepArgs&) { needs_milestone(w, 17, "a later milestone"); });

}  // namespace
