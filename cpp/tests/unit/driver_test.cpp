#include "driver.h"

#include <QApplication>
#include <QCoreApplication>
#include <catch2/catch_test_macros.hpp>
#include <cstdlib>
#include <filesystem>

#include "temp_dir.h"
#include "ui/main_window.h"

TEST_CASE("the driver starts the main window offscreen", "[driver]") {
    qputenv("QT_QPA_PLATFORM", "offscreen");
    static int argc = 1;
    static char name[] = "fileem_runner_tests";
    static char* argv[] = {name, nullptr};
    // never destroyed (see qt_app.h: the icon font's removal at a static QApplication's end crashes the exit)
    static QApplication* app = new QApplication(argc, argv);
    static_cast<void>(app);

    // the app shows the home folder: a temp one, with a temp config folder (never the user's own)
    fileem::testing::TempDir folder;
    std::filesystem::create_directories(folder / "home");
    std::filesystem::create_directories(folder / "config");
    qputenv("HOME", QByteArray::fromStdString((folder / "home").string()));
    qputenv("USERPROFILE", QByteArray::fromStdString((folder / "home").string()));
    qputenv("FILEEM_CONFIG_DIR", QByteArray::fromStdString((folder / "config").string()));
    qputenv("FILEEM_NO_LAUNCH", "1");
    fileem::bdd::Driver driver;
    driver.start_main_window();
    CHECK(driver.wait_until([&] { return driver.main_window_visible(); }));
    CHECK(driver.main_window().windowTitle().endsWith("fileEm"));
    CHECK(driver.wait_until([&] { return driver.tab().current_dir() == folder / "home"; }));
    // like Java's tabChanged: the shown folder's name leads the title
    CHECK(driver.wait_until([&] { return driver.main_window().windowTitle() == "home \u2014 fileEm"; }));
}
