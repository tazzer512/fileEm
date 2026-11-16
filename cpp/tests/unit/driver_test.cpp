#include "driver.h"

#include <QApplication>
#include <catch2/catch_test_macros.hpp>

#include "ui/main_window.h"

TEST_CASE("the driver starts the main window offscreen", "[driver]") {
    qputenv("QT_QPA_PLATFORM", "offscreen");
    static int argc = 1;
    static char name[] = "fileem_runner_tests";
    static char* argv[] = {name, nullptr};
    static QApplication app(argc, argv);

    fileem::bdd::Driver driver;
    driver.start_main_window();
    CHECK(driver.wait_until([&] { return driver.main_window_visible(); }));
    CHECK(driver.main_window().windowTitle() == "fileEm");
}
