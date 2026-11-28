// Steps of spec/features/ui/columns_and_keyboard.feature.
#include <QAction>
#include <QMenu>
#include <chrono>
#include <fstream>

#include "core/natural_order.h"
#include "ui/file_table.h"
#include "ui/search_window.h"
#include <QHeaderView>
#include "ui_common.h"

namespace {

namespace fs = std::filesystem;
using fileem::bdd::Driver;
using fileem::bdd::StepArgs;
using fileem::bdd::World;
using fileem::columns::Column;
using namespace fileem::bdd::ui_steps;

Column column_titled(const std::string& title) {
    for (Column c : fileem::columns::kAll) {
        if (title == fileem::columns::info(c).title) {
            return c;
        }
    }
    throw std::runtime_error("no column \"" + title + "\"");
}

std::string shown_columns(Driver& d) {
    std::string out;
    for (Column c : d.table().shown_columns()) {
        out += (out.empty() ? "" : ", ") + std::string(fileem::columns::info(c).title);
    }
    return out;
}

const fileem::bdd::Step columns_are("the columns are {string}", [](World& w, const StepArgs& a) {
    if (fileem::ui::SearchWindow* sw = current_search(w)) {
        std::string titles;
        const auto* header = sw->table()->horizontalHeader();
        for (int c = 0; c < header->count(); ++c) {
            titles += (titles.empty() ? "" : ", ") +
                      header->model()->headerData(header->logicalIndex(c), Qt::Horizontal).toString().toStdString();
        }
        expect(titles == a.str(0), "the search window's columns are \"" + titles + "\"");
        return;
    }
    Driver& d = w.app();
    expect(d.wait_until([&] { return shown_columns(d) == a.str(0); }),
           "the columns are \"" + shown_columns(d) + "\", not \"" + a.str(0) + "\"");
});

const fileem::bdd::Step turn_on("I turn on {string} and {string} in the column header menu", [](World& w,
                                                                                                const StepArgs& a) {
    Driver& d = w.app();
    for (int i = 0; i < 2; ++i) {
        QMenu* menu = d.table().column_menu();  // built fresh for every opening, like the right click does
        bool found = false;
        for (QAction* act : menu->actions()) {
            if (act->text() == QString::fromStdString(a.str(static_cast<std::size_t>(i)))) {
                found = true;
                if (!act->isChecked()) {
                    act->trigger();
                }
            }
        }
        expect(found, "the column menu has no \"" + a.str(static_cast<std::size_t>(i)) + "\"");
    }
});

const fileem::bdd::Step make_wide("I make the {string} column {int} px wide", [](World& w, const StepArgs& a) {
    w.app().table().set_column_width(column_titled(a.str(0)), static_cast<int>(a.integer(1)));
});

const fileem::bdd::Step drag_before("I drag the {string} column before {string}", [](World& w, const StepArgs& a) {
    w.app().table().move_column_before(column_titled(a.str(0)), column_titled(a.str(1)));
});

const fileem::bdd::Step restarts("fileEm restarts with the same session", [](World& w, const StepArgs&) {
    w.app().restart();
    w.app().wait_idle();
});

const fileem::bdd::Step column_is_wide("the {string} column is {int} px wide", [](World& w, const StepArgs& a) {
    Driver& d = w.app();
    const Column c = column_titled(a.str(0));
    expect(d.wait_until([&] { return d.table().column_width(c) == a.integer(1); }),
           "the column is " + std::to_string(d.table().column_width(c)) + " px wide");
});

// ---- sorting ----

const fileem::bdd::Step different_files("files with different names, sizes, types and dates", [](World& w,
                                                                                                 const StepArgs&) {
    fs::create_directories(w.path("zdir"));
    fs::create_directories(w.path("Adir"));
    struct F {
        const char* name;
        std::size_t size;
        int age_minutes;
    };
    const F files[] = {{"beta10.txt", 30, 50}, {"Beta2.txt", 10, 10}, {"alpha.png", 500, 30}, {"gamma.zip", 70, 5},
                       {"delta", 5, 40},       {"Eps.TXT", 200, 20},  {"zeta.md", 1, 60},     {"theta.png", 90, 15}};
    const auto now = fs::file_time_type::clock::now();
    for (const F& f : files) {
        write_file(w.path(f.name), std::string(f.size, 'x'));
        fs::last_write_time(w.path(f.name), now - std::chrono::minutes(f.age_minutes));
    }
});

const fileem::bdd::Step sort_by("I sort by {string}", [](World& w, const StepArgs& a) {
    w.app().table().sort_by(column_titled(a.str(0)), true);
    w.app().wait_idle();
});

int compare_by(const fileem::FileEntry& x, const fileem::FileEntry& y, Column c) {
    const auto three = [](auto l, auto r) { return l < r ? -1 : l > r ? 1 : 0; };
    switch (c) {
        case Column::Size:
            return three(x.size(), y.size());
        case Column::Type:
            return fileem::natural_order::compare(x.type(), y.type());
        case Column::Modified:
            return three(x.modified().value_or(fileem::FileTime{}), y.modified().value_or(fileem::FileTime{}));
        case Column::Created:
            return three(x.created().value_or(fileem::FileTime{}), y.created().value_or(fileem::FileTime{}));
        case Column::Extension:
            return fileem::natural_order::compare(x.extension(), y.extension());
        default:
            return 0;
    }
}

const fileem::bdd::Step sorted_ok(
    "folders stay first and the files are in {string} order, ties by natural name", [](World& w, const StepArgs& a) {
        Driver& d = w.app();
        const Column column = column_titled(a.str(0));
        std::vector<fileem::FileEntry> folders;
        std::vector<fileem::FileEntry> files;
        for (const auto& e : fs::directory_iterator(w.tmp())) {
            auto entry = fileem::FileEntry::read(e.path());
            (entry.is_directory() ? folders : files).push_back(entry);
        }
        const auto by = [&](const fileem::FileEntry& x, const fileem::FileEntry& y) {
            const int c = compare_by(x, y, column);
            return c != 0 ? c < 0 : fileem::natural_order::compare(x.name(), y.name()) < 0;
        };
        std::sort(files.begin(), files.end(), by);
        // folders come first and are ordered by the column too (their size is unknown, their times are real)
        std::sort(folders.begin(), folders.end(), by);
        std::vector<std::string> want;
        for (const auto& e : folders) {
            want.push_back(e.name());
        }
        for (const auto& e : files) {
            want.push_back(e.name());
        }
        expect(d.wait_until([&] { return visible_list(w) == want; }),
               "the list shows \"" + join(visible_list(w)) + "\", not \"" + join(want) + "\"");
    });

// ---- the keyboard ----

const fileem::bdd::Step selected_and_focus("{string} is selected and the focus is on {string}", [](World& w,
                                                                                                   const StepArgs& a) {
    Driver& d = w.app();
    const std::vector<std::string> want = split_names(a.str(0));
    const auto focus_name = [&] {
        const int row = d.table().focused_row();
        return row < 0 ? std::string() : d.tab().list_model().entry(row).name();
    };
    expect(d.wait_until([&] { return d.selected_names() == want && focus_name() == a.str(1); }),
           "\"" + join(d.selected_names()) + "\" is selected, the focus is on \"" + focus_name() + "\"");
});

const fileem::bdd::Step all_n_selected("all {int} files are selected", [](World& w, const StepArgs& a) {
    Driver& d = w.app();
    expect(d.wait_until([&] { return static_cast<long>(d.selected_names().size()) == a.integer(0); }),
           std::to_string(d.selected_names().size()) + " files are selected");
});

const fileem::bdd::Step page_further("a file a page further down is selected", [](World& w, const StepArgs&) {
    Driver& d = w.app();
    const int page = d.table().visible_rows();
    expect(d.wait_until([&] {
        const auto names = d.selected_names();
        const int row = d.table().focused_row();
        return names.size() == 1 && row >= page - 3 && row <= page + 1;
    }),
           "no file about " + std::to_string(page) + " rows down is selected (focus row " +
               std::to_string(d.table().focused_row()) + ")");
});

}  // namespace
