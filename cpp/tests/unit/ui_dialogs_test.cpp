// The dialogs and the operation starter (Java Dialogs / OperationUi). They run on the offscreen Qt
// application; the scenarios of ui/file_commands drive them through the main window.
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QWidget>
#include <catch2/catch_test_macros.hpp>
#include <fstream>

#include "qt_app.h"
#include "temp_dir.h"
#include "ui/dialogs.h"
#include "ui/operation_ui.h"

using namespace fileem;
using fileem::testing::TempDir;
using fileem::testing::write_file;
namespace fs = std::filesystem;

namespace {

QPushButton* button(QDialog* d, const char* name) {
    return d->findChild<QPushButton*>(QString::fromLatin1(name));
}

bool wait_for(const std::function<bool()>& done) {
    QElapsedTimer t;
    t.start();
    while (!done() && t.elapsed() < 10000) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
    }
    return done();
}

}  // namespace

TEST_CASE("a name dialog preselects only the base name", "[ui][qt]") {
    testing::qt_app();
    QWidget owner;
    std::string got;
    QDialog* d = ui::dialogs::ask_name(&owner, "Rename", "New name:", "report.final.txt", nullptr,
                                       [&](const std::string& n) { got = n; });
    auto* editor = d->findChild<QLineEdit*>(QStringLiteral("dialog-editor"));
    REQUIRE(editor != nullptr);
    CHECK(editor->selectedText() == QStringLiteral("report.final"));
    button(d, "dialog-cancel")->click();
    CHECK(got.empty());
}

TEST_CASE("a name dialog stays open on an invalid or refused name", "[ui][qt]") {
    testing::qt_app();
    QWidget owner;
    std::string got;
    QDialog* d = ui::dialogs::ask_name(
        &owner, "New folder", "Name:", "New folder",
        [](const std::string& n) -> std::optional<std::string> {
            return n == "taken" ? std::optional<std::string>("An item named \"taken\" already exists.") : std::nullopt;
        },
        [&](const std::string& n) { got = n; });
    auto* editor = d->findChild<QLineEdit*>(QStringLiteral("dialog-editor"));
    auto* error = d->findChild<QLabel*>(QStringLiteral("dialog-error"));
    for (const char* bad : {"a/b", "", "taken"}) {
        editor->setText(QString::fromLatin1(bad));
        button(d, "dialog-ok")->click();
        CHECK(d->isVisible());
        CHECK(!error->isHidden());
        CHECK(got.empty());
    }
    editor->setText(QStringLiteral("  fine  "));
    button(d, "dialog-ok")->click();
    CHECK(got == "fine");  // trimmed
    CHECK(!d->isVisible());
}

TEST_CASE("a confirm dialog acts only on its accept button", "[ui][qt]") {
    testing::qt_app();
    QWidget owner;
    int accepted = 0;
    QDialog* d = ui::dialogs::confirm(&owner, "Delete", "Sure?", "Delete", [&] { ++accepted; });
    button(d, "dialog-cancel")->click();
    CHECK(accepted == 0);
    d = ui::dialogs::confirm(&owner, "Delete", "Sure?", "Delete", [&] { ++accepted; });
    CHECK(button(d, "dialog-ok")->text() == QStringLiteral("Delete"));
    button(d, "dialog-ok")->click();
    CHECK(accepted == 1);
}

TEST_CASE("an operation reports the folders it touched, and a quick one shows no row", "[ui][qt][ops]") {
    testing::qt_app();
    TempDir tmp;
    fs::create_directories(tmp.path() / "from");
    fs::create_directories(tmp.path() / "to");
    write_file(tmp.path() / "from" / "a.txt", "a");
    ui::Services services(nullptr);
    QWidget owner;
    ui::OperationUi ui_ops(services, &owner);
    std::set<fs::path> touched;
    ui_ops.run(ops::Kind::Copy, {tmp.path() / "from" / "a.txt"}, tmp.path() / "to",
               [&](const std::set<fs::path>& dirs) { touched = dirs; });
    REQUIRE(wait_for([&] { return !touched.empty(); }));
    CHECK(touched == std::set<fs::path>{tmp.path() / "to", tmp.path() / "from"});
    CHECK(fs::exists(tmp.path() / "to" / "a.txt"));
    CHECK(ui_ops.running_count() == 0);
    CHECK(ui_ops.rows_shown() == 0);
}

TEST_CASE("a name conflict never overwrites in M7a: the operation cancels", "[ui][qt][ops]") {
    testing::qt_app();
    TempDir tmp;
    fs::create_directories(tmp.path() / "from");
    fs::create_directories(tmp.path() / "to");
    write_file(tmp.path() / "from" / "a.txt", "new");
    write_file(tmp.path() / "to" / "a.txt", "existing");
    ui::Services services(nullptr);
    QWidget owner;
    ui::OperationUi ui_ops(services, &owner);
    bool done = false;
    ui_ops.run(ops::Kind::Copy, {tmp.path() / "from" / "a.txt"}, tmp.path() / "to",
               [&](const std::set<fs::path>&) { done = true; });
    REQUIRE(wait_for([&] { return done; }));
    std::ifstream in(tmp.path() / "to" / "a.txt");
    std::string content((std::istreambuf_iterator<char>(in)), {});
    CHECK(content == "existing");
}
