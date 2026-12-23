// The preview's archives, their tree and the files in them, inside a real main window (preview_fixture.h).
#include <QApplication>
#include <QCheckBox>
#include <QDialog>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QTreeWidget>
#include <atomic>
#include <catch2/catch_test_macros.hpp>
#include <cstdio>
#include <thread>

#include "core/model3mf.h"
#include "core/preview_lines.h"
#include "core/preview_text.h"
#include "preview_fixture.h"
#include "ui/archive_view.h"
#include "ui/preview_window.h"

using namespace fileem;
using fileem::testing::TempDir;
using ui::PreviewPane;
using namespace fileem::preview_tests;
namespace fs = std::filesystem;

// Asked for 2026-12-08: an archive shows its folders and files; one that can't be read says why. Since 2026-12-11 as
// a tree to walk through (its text form is still the pane's text).
TEST_CASE("an archive shows the folders and files in it", "[ui][qt][preview][listing]") {
    Fixture f;
    write_bytes(f.dir / "pack.zip", fixtures::zip_store({{"docs/readme.txt", fixtures::text("hello")},
                                                        {"top.txt", fixtures::text("top")}}));
    write_bytes(f.dir / "junk.7z", fixtures::text("not an archive"));
    f.start();
    f.on();
    f.select("pack.zip");
    REQUIRE(wait_for([&] { return f.pane().text().startsWith(QStringLiteral("ZIP archive")); }));
    CHECK(f.pane().content() == PreviewPane::Content::Archive);
    const QString text = f.pane().text();
    CHECK(text.startsWith(QStringLiteral("ZIP archive · 2 files, 1 folder · 8 bytes\n\ndocs/\n  readme.txt  5 bytes")));
    CHECK(text.contains(QStringLiteral("\ntop.txt       3 bytes")));
    ui::ArchiveView* view = f.pane().archive_view();
    REQUIRE(view->isVisibleTo(&f.pane()));
    QTreeWidget* tree = view->tree_widget();
    REQUIRE(tree->topLevelItemCount() == 2);
    CHECK(tree->topLevelItem(0)->text(0) == QStringLiteral("docs"));
    CHECK(tree->topLevelItem(0)->child(0)->text(0) == QStringLiteral("readme.txt"));
    CHECK(tree->topLevelItem(0)->child(0)->text(1) == QStringLiteral("5 bytes"));
    CHECK(tree->topLevelItem(1)->text(0) == QStringLiteral("top.txt"));
    CHECK(view->findChild<QLabel*>(QStringLiteral("archive-summary"))->text() ==
          QStringLiteral("ZIP archive · 2 files, 1 folder · 8 bytes"));
    CHECK_FALSE(f.pane().button(QStringLiteral("preview-format"))->isVisibleTo(&f.pane()));

    f.select("junk.7z");
    REQUIRE(wait_for([&] { return f.pane().content() == PreviewPane::Content::Message; }));
    CHECK(view->tree_widget()->topLevelItemCount() == 0);  // the tree went with it
}

// Asked for 2026-12-11: walk through an archive, preview a file in it, extract files and folders from it.
TEST_CASE("a file selected in an archive's tree is previewed below it", "[ui][qt][preview][listing]") {
    Fixture f;
    fixtures::Bytes binary{0, 1, 2, 0, 0, 3};
    write_bytes(f.dir / "pack.zip", fixtures::zip_store({{"docs/readme.txt", fixtures::text("hello")},
                                                        {"pic/dot.png", png(3, 2)},
                                                        {"data.bin", binary}}));
    f.start();
    f.on();
    f.select("pack.zip");
    REQUIRE(wait_for([&] { return f.pane().content() == PreviewPane::Content::Archive; }));
    ui::ArchiveView* view = f.pane().archive_view();
    CHECK(view->entry_message() == QStringLiteral("Select a file to preview it."));

    REQUIRE(view->select_path("docs/readme.txt"));
    REQUIRE(wait_for([&] { return view->entry_text() == QStringLiteral("hello"); }));
    CHECK_FALSE(f.preview().loading_entry());

    REQUIRE(view->select_path("pic/dot.png"));
    REQUIRE(wait_for([&] { return view->shows_entry_image(); }));
    CHECK(view->entry_image_size() == QSize(3, 2));

    REQUIRE(view->select_path("data.bin"));
    REQUIRE(wait_for([&] { return view->entry_message().contains(QStringLiteral("no preview")); }));
    CHECK(view->entry_message().startsWith(QStringLiteral("data.bin\n6 bytes")));

    REQUIRE(view->select_path("docs"));  // a folder: its name and how much is in it
    REQUIRE(wait_for([&] { return view->entry_message() == QStringLiteral("docs\nFolder · 1 item"); }));

    // files picked quickly one after another: the last one shows, never a read that comes back later
    REQUIRE(view->select_path("docs/readme.txt"));
    REQUIRE(wait_for([&] { return view->entry_text() == QStringLiteral("hello"); }));
    REQUIRE(view->select_path("pic/dot.png"));
    REQUIRE(view->select_path("data.bin"));
    REQUIRE(wait_for([&] { return !f.preview().loading_entry(); }));
    CHECK(view->entry_message().contains(QStringLiteral("no preview")));
    CHECK_FALSE(view->shows_entry_image());
}

TEST_CASE("the archive tree's menu extracts the selected files and folders", "[ui][qt][preview][listing][chosen]") {
    Fixture f;
    write_bytes(f.dir / "pack.zip", fixtures::zip_store({{"proj/docs/readme.txt", fixtures::text("hello")},
                                                        {"proj/top.txt", fixtures::text("top")}}));
    write_bytes(f.dir / "pack.tar", ustar("a.txt", "abc"));
    f.start();
    f.on();
    f.select("pack.zip");
    REQUIRE(wait_for([&] { return f.pane().content() == PreviewPane::Content::Archive; }));
    ui::ArchiveView* view = f.pane().archive_view();

    // Extract here: next to the archive, as itself, and selected in the list
    REQUIRE(view->select_path("proj/docs/readme.txt"));
    {
        const auto menu = view->make_menu();
        QAction* here = menu_action(*menu, "archive-extract-here");
        REQUIRE(here != nullptr);
        REQUIRE(here->isEnabled());
        here->trigger();
    }
    REQUIRE(wait_for([&] { return fs::exists(f.dir / "readme.txt"); }));
    CHECK(read_text(f.dir / "readme.txt") == "hello");
    CHECK_FALSE(fs::exists(f.dir / "proj"));
    REQUIRE(wait_for([&] { return f.window->operations().running_count() == 0; }));

    // Extract to…: a folder named in the dialog, made when it isn't there yet
    REQUIRE(view->select_path("proj/docs"));
    QDialog* dialog = nullptr;
    {
        const auto menu = view->make_menu();
        menu_action(*menu, "archive-extract-to")->trigger();
    }
    for (QWidget* w : QApplication::topLevelWidgets()) {
        if (auto* d = qobject_cast<QDialog*>(w); d != nullptr && d->isVisible()) {
            dialog = d;
        }
    }
    REQUIRE(dialog != nullptr);
    // on the window the pane is in (the preview's own here; the main window while docked)
    REQUIRE(dialog->parentWidget() != nullptr);
    CHECK(dialog->parentWidget()->window() == f.pane().window());
    auto* editor = dialog->findChild<QLineEdit*>(QStringLiteral("dialog-editor"));
    REQUIRE(editor != nullptr);
    CHECK(editor->text().toStdString() == f.dir.string());  // starts at the archive's folder
    editor->setText(QString::fromStdString((f.dir / "out" / "here").string()));
    dialog->findChild<QPushButton*>(QStringLiteral("dialog-ok"))->click();
    REQUIRE(wait_for([&] { return fs::exists(f.dir / "out" / "here" / "docs" / "readme.txt"); }));
    CHECK(read_text(f.dir / "out" / "here" / "docs" / "readme.txt") == "hello");
    CHECK_FALSE(fs::exists(f.dir / "out" / "here" / "top.txt"));
    REQUIRE(wait_for([&] { return f.window->operations().running_count() == 0; }));

    // a tar archive is listed, but Extract doesn't take tar: the commands say so
    // (the list reloads after an extraction, which may drop a selection made meanwhile: select until it sticks)
    f.wait_idle();
    REQUIRE(wait_for([&] {
        f.select("pack.tar");
        return f.pane().text().startsWith(QStringLiteral("tar archive"));
    }));
    INFO(f.pane().text().toStdString());
    REQUIRE(view->select_path("a.txt"));
    REQUIRE(wait_for([&] { return view->entry_text() == QStringLiteral("abc"); }));  // previewed all the same
    const auto menu = view->make_menu();
    QAction* here = menu_action(*menu, "archive-extract-here");
    CHECK_FALSE(here->isEnabled());
    CHECK(here->toolTip() == QStringLiteral("Only ZIP, 7z and RAR archives can be extracted"));
    CHECK_FALSE(menu_action(*menu, "archive-extract-to")->isEnabled());

    // docked, the folder is asked for on the main window (the preview's own window is hidden then)
    f.preview().set_docked(true);
    REQUIRE(wait_for([&] {
        f.select("pack.zip");
        return f.pane().text().startsWith(QStringLiteral("ZIP archive"));
    }));
    REQUIRE(view->select_path("proj/top.txt"));
    {
        const auto again = view->make_menu();
        menu_action(*again, "archive-extract-to")->trigger();
    }
    QDialog* docked_dialog = nullptr;
    for (QWidget* w : QApplication::topLevelWidgets()) {
        if (auto* d = qobject_cast<QDialog*>(w); d != nullptr && d->isVisible()) {
            docked_dialog = d;
        }
    }
    REQUIRE(docked_dialog != nullptr);
    REQUIRE(docked_dialog->parentWidget() != nullptr);
    CHECK(docked_dialog->parentWidget()->window() == f.window.get());
    docked_dialog->findChild<QPushButton*>(QStringLiteral("dialog-cancel"))->click();
}

TEST_CASE("an archive's sizes and dates stand in columns, right-aligned under their headers", "[ui][qt][preview][listing]") {
    Fixture f;
    write_bytes(f.dir / "pack.zip", fixtures::zip_store({{"a.txt", fixtures::text("hello")},
                                                        {"docs/long.txt", fixtures::text(std::string(5000, 'x'))}}));
    f.start();
    f.on();
    f.select("pack.zip");
    REQUIRE(wait_for([&] { return f.pane().content() == PreviewPane::Content::Archive; }));
    QTreeWidget* tree = f.pane().archive_view()->tree_widget();
    const QFontMetrics metrics(tree->font());
    for (const int column : {1, 2}) {
        CHECK((Qt::Alignment(tree->headerItem()->textAlignment(column)) & Qt::AlignRight) != 0);
        for (QTreeWidgetItemIterator it(tree); *it != nullptr; ++it) {
            if ((*it)->text(column).isEmpty()) {
                continue;  // a folder has no size of its own
            }
            INFO((*it)->text(0).toStdString() << " column " << column);
            CHECK((Qt::Alignment((*it)->textAlignment(column)) & Qt::AlignRight) != 0);
            CHECK(metrics.horizontalAdvance((*it)->text(column)) < tree->columnWidth(column));  // nothing cut off
        }
    }
}

TEST_CASE("ticked files of an archive are extracted with the buttons under the tree", "[ui][qt][preview][listing][chosen]") {
    Fixture f;
    write_bytes(f.dir / "pack.zip", fixtures::zip_store({{"docs/one.txt", fixtures::text("1")},
                                                        {"docs/two.txt", fixtures::text("2")},
                                                        {"top.txt", fixtures::text("top")}}));
    f.start();
    f.on();
    f.select("pack.zip");
    REQUIRE(wait_for([&] { return f.pane().content() == PreviewPane::Content::Archive; }));
    ui::ArchiveView* view = f.pane().archive_view();
    QPushButton* here = button(*view, "archive-button-here");
    auto* all = view->findChild<QCheckBox*>(QStringLiteral("archive-tick-all"));
    REQUIRE(all != nullptr);
    CHECK_FALSE(here->isEnabled());  // nothing ticked or selected
    CHECK(view->chosen_paths().empty());
    using Paths = std::vector<std::string>;

    // a folder's box stands for all in it; a file selected for its preview isn't what gets extracted then
    REQUIRE(view->set_ticked("docs", true));
    CHECK(view->ticked_paths() == Paths{"docs"});
    REQUIRE(view->set_ticked("docs/one.txt", false));
    REQUIRE(view->select_path("top.txt"));
    CHECK(view->ticked_paths() == Paths{"docs/two.txt"});
    CHECK(view->chosen_paths() == Paths{"docs/two.txt"});
    REQUIRE(wait_for([&] { return all->text() == QStringLiteral("1 selected"); }));
    CHECK(all->checkState() == Qt::PartiallyChecked);
    CHECK_FALSE(view->set_ticked("nothing.txt", true));

    REQUIRE(here->isEnabled());
    here->click();
    REQUIRE(wait_for([&] { return fs::exists(f.dir / "two.txt"); }));
    REQUIRE(wait_for([&] { return f.window->operations().running_count() == 0; }));
    CHECK(read_text(f.dir / "two.txt") == "2");
    CHECK_FALSE(fs::exists(f.dir / "one.txt"));
    CHECK_FALSE(fs::exists(f.dir / "top.txt"));

    // the box in the bar ticks everything, then clears it
    view->tick_all(false);
    CHECK(all->checkState() == Qt::Unchecked);
    CHECK(view->chosen_paths() == view->selected_paths());  // nothing ticked: the selected row
    all->click();
    CHECK(view->ticked_paths().size() == 2);
    CHECK(all->checkState() == Qt::Checked);
    all->click();
    CHECK(view->ticked_paths().empty());
}

TEST_CASE("a file in an archive without a preview shows as text or raw when asked for", "[ui][qt][preview][listing][showas]") {
    Fixture f;
    write_bytes(f.dir / "pack.zip", fixtures::zip_store({{"data.bin", fixtures::Bytes{'o', 'k', 0, 1, 2}},
                                                        {"docs/a.txt", fixtures::text("a")}}));
    f.start();
    f.on();
    f.select("pack.zip");
    REQUIRE(wait_for([&] { return f.pane().content() == PreviewPane::Content::Archive; }));
    ui::ArchiveView* view = f.pane().archive_view();
    REQUIRE(view->select_path("data.bin"));
    QPushButton* raw = button(*view, "archive-entry-as-raw");
    REQUIRE(wait_for([&] { return raw->isVisible(); }));
    raw->click();
    REQUIRE(wait_for([&] { return view->entry_text().startsWith(QStringLiteral("00000000  6f 6b 00 01 02")); }));
    REQUIRE(view->select_path("docs"));  // a folder offers nothing
    REQUIRE(wait_for([&] { return view->entry_message().startsWith(QStringLiteral("docs")); }));
    CHECK_FALSE(raw->isVisible());
    REQUIRE(view->select_path("data.bin"));
    REQUIRE(wait_for([&] { return raw->isVisible(); }));
    button(*view, "archive-entry-as-text")->click();
    REQUIRE(wait_for([&] { return view->entry_text().startsWith(QStringLiteral("ok")); }));
}

TEST_CASE("files in an archive are read one at a time, and a slow one can be cancelled", "[ui][qt][preview][listing][hang]") {
    Fixture f;
    write_bytes(f.dir / "pack.zip", fixtures::zip_store({{"a.txt", fixtures::text("A")},
                                                        {"b.txt", fixtures::text("B")},
                                                        {"c.txt", fixtures::text("C")}}));
    f.start();
    f.on();
    f.select("pack.zip");
    REQUIRE(wait_for([&] { return f.pane().content() == PreviewPane::Content::Archive; }));
    ui::ArchiveView* view = f.pane().archive_view();

    struct State {
        std::atomic<int> reading{0};
        std::atomic<int> most{0};
        std::atomic<int> started{0};
        std::atomic<bool> hold{true};
    };
    const auto state = std::make_shared<State>();
    ui::PreviewWindow::set_load_hook([state](const fs::path&, const std::stop_token& stop) {
        const int now = ++state->reading;
        ++state->started;
        for (int most = state->most.load(); now > most && !state->most.compare_exchange_weak(most, now);) {
        }
        while (state->hold && !stop.stop_requested()) {
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
        if (stop.stop_requested()) {
            std::this_thread::sleep_for(std::chrono::milliseconds(150));  // it takes a moment to stop
        }
        --state->reading;
    });

    // walking through the files: each stopped one ends before the next is read
    REQUIRE(view->select_path("a.txt"));
    REQUIRE(wait_for([&] { return state->started == 1; }));
    REQUIRE(view->select_path("b.txt"));
    REQUIRE(wait_for([&] { return state->started == 2; }));
    REQUIRE(view->select_path("c.txt"));
    REQUIRE(wait_for([&] { return state->started == 3; }));
    CHECK(state->most == 1);

    // it takes long: it says so and offers to stop
    QPushButton* stop = button(*view, "archive-entry-stop");
    QPushButton* again = button(*view, "archive-entry-again");
    REQUIRE(wait_for([&] { return stop->isVisible(); }));
    CHECK(view->entry_message().startsWith(QStringLiteral("c.txt\nLoading")));
    CHECK_FALSE(again->isVisible());
    stop->click();
    CHECK(view->entry_message() == QStringLiteral("c.txt\nCancelled."));
    CHECK_FALSE(f.preview().loading_entry());
    CHECK_FALSE(stop->isVisible());
    REQUIRE(wait_for([&] { return state->reading == 0; }));  // the job really ends

    // and it can be read after all
    state->hold = false;
    REQUIRE(again->isVisible());
    again->click();
    REQUIRE(wait_for([&] { return view->entry_text() == QStringLiteral("C"); }));
    CHECK(state->most == 1);
}
