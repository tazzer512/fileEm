// Steps of spec/features/ui/drag_drop_and_selection_box.feature. The offscreen platform has no drag
// loop, so a drag is the real press and move that start it plus `drag::set_executor`'s stand-in for
// the platform (enter, move and drop events on the target widget, inside the drag); the real
// QDrag::exec and a drag with another program are manual checks (the @manual scenario). The drop question is answered through the dialog's own buttons.
#include <QApplication>
#include <QElapsedTimer>
#include <QMimeData>
#include <QPointer>
#include <QScrollBar>
#include <QTimer>
#include <chrono>
#include <memory>

#include "ui/dialogs.h"
#include "ui/dnd.h"
#include "ui/explorer_side.h"
#include "ui/file_table.h"
#include "ui/folder_tree.h"
#include "ui/main_window.h"
#include "ui/qt_text.h"
#include "ui_common.h"

namespace {

namespace fs = std::filesystem;
using fileem::bdd::Driver;
using fileem::bdd::StepArgs;
using fileem::bdd::World;
using fileem::ui::DragGesture;
using fileem::ui::FileTable;
using namespace fileem::bdd::ui_steps;

struct DndState {
    // the drop-question scenario
    QPointer<DragGesture> gesture;
    std::shared_ptr<int> asked = std::make_shared<int>(0);
    // a box held down
    QPoint box_end;
    Qt::KeyboardModifiers box_modifiers = Qt::NoModifier;
    int scroll_before = 0;
    int anchor_row = -1;
};

DndState& state(World& w) {
    return w.state<DndState>();
}

int row_named(FileTable& t, const std::string& name) {
    for (int r = 0; r < t.list_model().rowCount(); ++r) {
        if (t.list_model().entry(r).name() == name) {
            t.scrollTo(t.list_model().index(r, 0));
            return r;
        }
    }
    throw std::runtime_error("\"" + name + "\" is not in the list");
}

QPoint empty_space(FileTable& t) {
    return QPoint(t.viewport()->width() / 2, t.viewport()->height() - 4);
}

// ---- files ----

const fileem::bdd::Step folder_and_file("a folder {string} and a file {string} containing {string}",
                                        [](World& w, const StepArgs& a) {
                                            fs::create_directories(w.path(a.str(0)));
                                            write_file(w.path(a.str(1)), a.str(2));
                                        });

const fileem::bdd::Step files_and_folder("the files {string} and a folder {string}", [](World& w, const StepArgs& a) {
    for (const std::string& n : split_names(a.str(0))) {
        write_file(w.path(n), "x");
    }
    fs::create_directories(w.path(a.str(1)));
});

const fileem::bdd::Step n_files("{int} files", [](World& w, const StepArgs& a) {
    for (int i = 1; i <= a.integer(0); ++i) {
        char name[32];
        std::snprintf(name, sizeof name, "file%03d.txt", i);
        write_file(w.path(name), "x");
    }
});

// ---- drops ----

const fileem::bdd::Step drag_by_name("I drag {string} by its name onto {string}", [](World& w, const StepArgs& a) {
    Driver& d = w.app();
    FileTable& t = d.table();
    const int from = row_named(t, a.str(0));
    const int to = row_named(t, a.str(1));
    d.drag(t.viewport(), t.name_point(from), t.viewport(), t.name_point(to));
});

const fileem::bdd::Step click_in_question("I click {string} in the drop question", [](World& w, const StepArgs& a) {
    Driver& d = w.app();
    QDialog& dialog = d.wait_dialog();
    expect(dialog.windowTitle() == QStringLiteral("Move or copy"), "the dialog is not the drop question");
    d.click_dialog_button(a.str(0));
});

const fileem::bdd::Step no_operation("no operation was started", [](World& w, const StepArgs&) {
    Driver& d = w.app();
    d.wait_idle();
    expect(d.main_window().operations().started_total() == 0, "an operation was started");
});

// ---- when the question is asked ----

const fileem::bdd::Step internal_drop("an internal drop whose drag has not reported its end yet",
                                      [](World& w, const StepArgs&) {
                                          Driver& d = w.app();
                                          DndState& s = state(w);
                                          s.gesture = new DragGesture(&d.main_window());
                                          const auto asked = s.asked;
                                          d.main_window().after_drag(s.gesture, [asked] { ++*asked; });
                                      });

const fileem::bdd::Step not_asked("the drop question is not asked yet", [](World& w, const StepArgs&) {
    Driver& d = w.app();
    d.wait_until([] { return false; }, std::chrono::milliseconds(150));
    expect(*state(w).asked == 0, "the question was asked while the drag was still finishing");
});

const fileem::bdd::Step drag_ends("the drag reports its end", [](World& w, const StepArgs&) {
    state(w).gesture->finish();
});

const fileem::bdd::Step asked_once("the drop question is asked once", [](World& w, const StepArgs&) {
    Driver& d = w.app();
    DndState& s = state(w);
    expect(d.wait_until([&] { return *s.asked == 1; }), "the question was not asked after the drag ended");
    s.gesture->finish();  // a second report changes nothing
    d.wait_until([] { return false; }, std::chrono::milliseconds(150));
    expect(*s.asked == 1, "the question was asked again");
});

const fileem::bdd::Step external_drop("a drop from another application is asked right after the drop",
                                      [](World& w, const StepArgs&) {
                                          Driver& d = w.app();
                                          auto asked = std::make_shared<int>(0);
                                          d.main_window().after_drag(nullptr, [asked] { ++*asked; });
                                          expect(d.wait_until([&] { return *asked == 1; }, std::chrono::milliseconds(500)),
                                                 "the drop from another application was not asked right away");
                                      });

const fileem::bdd::Step lost_drag("a drop whose drag never reports its end is asked after 2 s",
                                  [](World& w, const StepArgs&) {
                                      Driver& d = w.app();
                                      auto asked = std::make_shared<int>(0);
                                      auto* never = new DragGesture(&d.main_window());
                                      QElapsedTimer clock;
                                      clock.start();
                                      d.main_window().after_drag(never, [asked] { ++*asked; });
                                      d.wait_until([] { return false; }, std::chrono::milliseconds(1500));
                                      expect(*asked == 0, "asked before the timeout");
                                      expect(d.wait_until([&] { return *asked == 1; }, std::chrono::seconds(3)),
                                             "never asked");
                                      expect(clock.elapsed() >= 1900, "asked before 2 s");
                                      delete never;
                                  });

// ---- refusing, and between the sides ----

/// Whether a drag of `path` over `widget` at `pos` is accepted: the enter and the move a platform delivers (a
/// move alone is never accepted, whatever the rules say). `from_elsewhere` drags a file that is not in any
/// folder shown, which proves the same helper does accept what may be dropped.
bool drag_over_accepted(QWidget* widget, const QPoint& pos, const fs::path& path) {
    std::unique_ptr<QMimeData> mime(fileem::ui::drag::make_mime({path}));
    const Qt::DropActions actions = Qt::CopyAction | Qt::MoveAction;
    QDragEnterEvent enter(pos, actions, mime.get(), Qt::LeftButton, Qt::NoModifier);
    enter.ignore();
    QCoreApplication::sendEvent(widget, &enter);
    QDragMoveEvent move(pos, actions, mime.get(), Qt::LeftButton, Qt::NoModifier);
    move.ignore();
    QCoreApplication::sendEvent(widget, &move);
    return move.isAccepted();
}

fs::path t_dir(Driver& d) {
    return d.tab().current_dir();
}

const fs::path outside_file(World& w) {
    const fs::path p = w.path("outside-the-folders/o.txt");
    write_file(p, "o");
    return p;
}

const fileem::bdd::Step list_refuses("dragging {string} onto empty space of the same list is refused",
                                     [](World& w, const StepArgs& a) {
                                         Driver& d = w.app();
                                         FileTable& t = d.table();
                                         expect(drag_over_accepted(t.viewport(), empty_space(t), outside_file(w)),
                                                "control: the list refuses a file from elsewhere");
                                         expect(!drag_over_accepted(t.viewport(), empty_space(t), t_dir(d) / a.str(0)),
                                                "the list accepts files that are in it already");
                                     });

const fileem::bdd::Step tree_refuses("dragging the folder {string} from the tree onto itself is refused",
                                     [](World& w, const StepArgs& a) {
                                         Driver& d = w.app();
                                         fileem::ui::TreeNode* n = d.tree_node(w.path(a.str(0)));
                                         expect(n != nullptr, "the tree has no item for the folder");
                                         auto& tree = d.tree();
                                         tree.scrollTo(tree.tree_model().index_of(n));
                                         const QPoint pos = tree.visualRect(tree.tree_model().index_of(n)).center();
                                         expect(drag_over_accepted(tree.viewport(), pos, outside_file(w)),
                                                "control: the tree refuses a file from elsewhere");
                                         expect(!drag_over_accepted(tree.viewport(), pos, w.path(a.str(0))),
                                                "the tree accepts a folder onto itself");
                                     });

const fileem::bdd::Step drag_to_right("I drag {string} onto empty space of the right list",
                                      [](World& w, const StepArgs& a) {
                                          Driver& d = w.app();
                                          FileTable& from = *d.main_window().left().active_tab()->table();
                                          FileTable& to = *d.main_window().right().active_tab()->table();
                                          d.drag(from.viewport(), from.name_point(row_named(from, a.str(0))),
                                                 to.viewport(), empty_space(to));
                                      });

const fileem::bdd::Step drag_to_tree("I drag {string} from the right list onto the tree folder {string}",
                                     [](World& w, const StepArgs& a) {
                                         Driver& d = w.app();
                                         auto& side = d.main_window().right();
                                         FileTable& from = *side.active_tab()->table();
                                         auto& tree = side.tree();
                                         expect(d.wait_until([&] { return tree.tree_model().find(w.path(a.str(1))) != nullptr; }),
                                                "the tree has no item for the folder");
                                         fileem::ui::TreeNode* n = tree.tree_model().find(w.path(a.str(1)));
                                         tree.scrollTo(tree.tree_model().index_of(n));
                                         d.drag(from.viewport(), from.name_point(row_named(from, a.str(0))),
                                                tree.viewport(), tree.visualRect(tree.tree_model().index_of(n)).center());
                                     });

// ---- the selection box ----

const fileem::bdd::Step press_and_drag("I press on the {word} cell of {string} and drag to {string} without releasing",
                                       [](World& w, const StepArgs& a) {
                                           Driver& d = w.app();
                                           FileTable& t = d.table();
                                           const auto column = a.str(0) == "Size" ? fileem::columns::Column::Size
                                                                                  : fileem::columns::Column::Type;
                                           const int from = row_named(t, a.str(1));
                                           const int to = row_named(t, a.str(2));
                                           const QPoint start = t.cell_point(from, column);
                                           const QPoint end = t.cell_point(to, fileem::columns::Column::Type);
                                           d.send_mouse(t.viewport(), QEvent::MouseButtonPress, start, Qt::LeftButton,
                                                        Qt::LeftButton);
                                           for (int i = 1; i <= 8; ++i) {
                                               d.send_mouse(t.viewport(), QEvent::MouseMove, start + (end - start) * i / 8,
                                                            Qt::NoButton, Qt::LeftButton);
                                           }
                                           state(w).box_end = end;
                                       });

const fileem::bdd::Step box_shown("the selection box is shown", [](World& w, const StepArgs&) {
    expect(w.app().table().marquee_active(), "no selection box is drawn");
    expect(!w.app().table().marquee_rect().isEmpty(), "the selection box is empty");
});

const fileem::bdd::Step release_mouse("I release the mouse", [](World& w, const StepArgs&) {
    Driver& d = w.app();
    d.send_mouse(d.table().viewport(), QEvent::MouseButtonRelease, state(w).box_end, Qt::LeftButton, Qt::NoButton,
                 state(w).box_modifiers);
});

const fileem::bdd::Step box_hidden("the selection box is hidden", [](World& w, const StepArgs&) {
    expect(!w.app().table().marquee_active(), "the selection box is still drawn");
});

const fileem::bdd::Step nothing_moved("no file was moved", [](World& w, const StepArgs&) {
    for (const std::string n : {"a.txt", "b.txt", "c.txt", "d.txt"}) {
        expect(fs::exists(w.path(n)), n + " is gone");
    }
});

const fileem::bdd::Step shift_box("I hold {string} and drag a box from below the last row up into {string}",
                                  [](World& w, const StepArgs& a) {
                                      Driver& d = w.app();
                                      FileTable& t = d.table();
                                      const Qt::KeyboardModifiers mods =
                                          a.str(0) == "Shift" ? Qt::ShiftModifier : Qt::ControlModifier;
                                      const int last = t.list_model().rowCount() - 1;
                                      const QRect last_rect = t.visualRect(t.list_model().index(last, 0));
                                      const QPoint start(t.viewport()->width() / 2, last_rect.bottom() + 30);
                                      const QPoint end = t.cell_point(row_named(t, a.str(1)), fileem::columns::Column::Modified);
                                      d.send_mouse(t.viewport(), QEvent::MouseButtonPress, start, Qt::LeftButton,
                                                   Qt::LeftButton, mods);
                                      for (int i = 1; i <= 8; ++i) {
                                          d.send_mouse(t.viewport(), QEvent::MouseMove, start + (end - start) * i / 8,
                                                       Qt::NoButton, Qt::LeftButton, mods);
                                      }
                                      d.send_mouse(t.viewport(), QEvent::MouseButtonRelease, end, Qt::LeftButton,
                                                   Qt::NoButton, mods);
                                  });

const fileem::bdd::Step keeps_focus("the list keeps the keyboard focus", [](World& w, const StepArgs&) {
    expect(w.app().table().hasFocus(), "the list lost the keyboard focus");
});

// Java scrolls with the box; Qt's list ends at its last row, so the box starts on the last row's Size cell (the
// rows fill the list: there is no empty space below them) and the mouse then goes past the top edge.
const fileem::bdd::Step box_past_top("I drag a box from empty space below the rows past the top edge of the list",
                                     [](World& w, const StepArgs&) {
                                         Driver& d = w.app();
                                         FileTable& t = d.table();
                                         t.scrollToBottom();
                                         d.wait_until([] { return false; }, std::chrono::milliseconds(50));
                                         DndState& s = state(w);
                                         s.anchor_row = t.list_model().rowCount() - 1;
                                         const QPoint start = t.cell_point(s.anchor_row, fileem::columns::Column::Size);
                                         d.send_mouse(t.viewport(), QEvent::MouseButtonPress, start, Qt::LeftButton,
                                                      Qt::LeftButton);
                                         for (int i = 1; i <= 4; ++i) {
                                             d.send_mouse(t.viewport(), QEvent::MouseMove, start - QPoint(0, 40 * i),
                                                          Qt::NoButton, Qt::LeftButton);
                                         }
                                         s.scroll_before = t.verticalScrollBar()->value();
                                         s.box_end = QPoint(start.x(), -30);
                                         d.send_mouse(t.viewport(), QEvent::MouseMove, s.box_end, Qt::NoButton, Qt::LeftButton);
                                     });

const fileem::bdd::Step scrolls_up("the list scrolls up while I hold the mouse there", [](World& w, const StepArgs&) {
    Driver& d = w.app();
    DndState& s = state(w);
    FileTable& t = d.table();
    expect(d.wait_until([&] { return t.verticalScrollBar()->value() < s.scroll_before - 200; }),
           "the list did not scroll up while the mouse was above it");
});

const fileem::bdd::Step keeps_anchor("the box keeps its anchor in the content", [](World& w, const StepArgs&) {
    Driver& d = w.app();
    DndState& s = state(w);
    FileTable& t = d.table();
    expect(t.marquee_active(), "the box is gone");
    const int top = t.indexAt(QPoint(5, 1)).row();
    // every row from the one at the top edge down to the anchor row is selected
    expect(d.wait_until([&] {
        const int first = std::max(0, t.indexAt(QPoint(5, 1)).row());
        return t.selectionModel()->isRowSelected(first, QModelIndex()) &&
               t.selectionModel()->isRowSelected(s.anchor_row, QModelIndex());
    }),
           "the rows between the top and the anchor row are not all selected (top row " + std::to_string(top) + ")");
    const auto selected = t.selected_paths().size();
    expect(selected > 20, "the box selected only " + std::to_string(selected) + " rows");
    d.send_mouse(t.viewport(), QEvent::MouseButtonRelease, s.box_end, Qt::LeftButton, Qt::NoButton);
    expect(!t.marquee_active(), "the box stays after the release");
});

}  // namespace
