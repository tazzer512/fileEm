// Steps of the theme scenarios of ui/themes_session_properties.feature and the About and icon scenarios of
// platform/clipboard_and_packaging.feature (M15). The theme is the process's: a scenario that changes it puts Classic
// light back when it ends.
#include <QApplication>
#include <QDialog>
#include <QLabel>
#include <QMenu>
#include <QMessageLogContext>
#include <QPointer>
#include <QSysInfo>
#include <QTableView>
#include <QTreeView>
#include <memory>
#include <regex>
#include <set>
#include <stdexcept>

#include "core/app_info.h"
#include "core/theme.h"
#include "ui/dialogs.h"
#include "ui/main_window.h"
#include "ui/qt_text.h"
#include "ui/themes.h"
#include "ui_common.h"

namespace {

using fileem::bdd::Driver;
using fileem::bdd::StepArgs;
using fileem::bdd::World;
using fileem::ui::MainWindow;
using namespace fileem::bdd::ui_steps;
namespace theme = fileem::theme;
namespace themes = fileem::ui::themes;

/// What a scenario opened, and the theme put back at its end.
struct ThemeState {
    std::unique_ptr<QWidget> window;  // "an open window with its own extra style sheet"
    QString own_sheet;
    QPointer<QDialog> dialog;
    QPointer<QMenu> menu;
    ~ThemeState() {
        delete dialog.data();
        themes::apply(theme::Family::Classic, false);
    }
};

ThemeState& state(World& w) {
    return w.state<ThemeState>();
}

/// A family by its label or the start of it ("Adwaita" is "Adwaita (GNOME)").
theme::Family family(const std::string& label) {
    for (theme::Family f : theme::kFamilies) {
        const std::string l(theme::label(f));
        if (l == label || l.rfind(label + " ", 0) == 0) {
            return f;
        }
    }
    throw std::runtime_error("no theme family \"" + label + "\"");
}

std::string look(theme::Family f, bool dark) {
    return std::string(theme::label(f)) + (dark ? " dark" : " light");
}

/// The theme is `f` in `dark` mode everywhere: the application's sheets and palette, and `widget` drawn with them.
void expect_theme(theme::Family f, bool dark, const QWidget* widget) {
    expect(themes::family() == f && themes::dark() == dark,
           "the theme is " + look(themes::family(), themes::dark()) + ", not " + look(f, dark));
    expect(themes::applied_sheets() == theme::sheets(f, dark), "the theme's sheets are not " + look(f, dark) + "'s");
    expect(qApp->styleSheet() == themes::style_sheet(f, dark), "the application's style sheet is not " + look(f, dark));
    if (widget != nullptr) {
        const QColor want = themes::palette(f, dark).color(QPalette::Window);
        // a gradient background (Aurora's windows) counts as its first stop, like the palette's colour
        const QBrush brush = widget->palette().brush(QPalette::Window);
        const QColor have = brush.gradient() != nullptr && !brush.gradient()->stops().isEmpty()
                                ? brush.gradient()->stops().first().second
                                : brush.color();
        expect(have == want, "the window's background is " + have.name().toStdString() + ", not " +
                                 want.name().toStdString() + " (" + look(f, dark) + ")");
    }
}

QStringList* captured = nullptr;

void capture(QtMsgType type, const QMessageLogContext&, const QString& message) {
    if (captured != nullptr && type != QtDebugMsg &&
        (message.contains(QStringLiteral("parse"), Qt::CaseInsensitive) ||
         message.contains(QStringLiteral("style"), Qt::CaseInsensitive))) {
        captured->append(message);
    }
}

/// The style sheet warnings Qt gives while it styles widgets of the kinds the sheets name with `sheet`.
QStringList style_warnings(const QString& sheet) {
    QStringList warnings;
    captured = &warnings;
    const QtMessageHandler before = qInstallMessageHandler(capture);
    {
        QWidget root;
        root.setObjectName(QStringLiteral("main-window"));
        auto* tree = new QTreeView(&root);
        tree->setObjectName(QStringLiteral("folder-tree"));
        auto* table = new QTableView(&root);
        table->setObjectName(QStringLiteral("file-table"));
        auto* label = new QLabel(QStringLiteral("x"), &root);
        QMenu menu;
        menu.addAction(QStringLiteral("Open"));
        root.setStyleSheet(sheet);
        menu.setStyleSheet(sheet);
        for (QWidget* w : std::initializer_list<QWidget*>{&root, tree, table, label, &menu}) {
            w->ensurePolished();
        }
    }
    qInstallMessageHandler(before);
    captured = nullptr;
    return warnings;
}

QAction* menu_item(QMenu* menu, const std::string& text) {
    for (QAction* a : menu->actions()) {
        const std::string t = fileem::ui::utf8(a->text());
        if (!a->isSeparator() && (t == text || t.rfind(text + " ", 0) == 0)) {
            return a;
        }
    }
    throw std::runtime_error("the palette menu has no \"" + text + "\"");
}

QDialog* about_box(MainWindow& mw) {
    for (QDialog* d : mw.findChildren<QDialog*>(QStringLiteral("about"))) {
        if (d->isVisible()) {
            return d;
        }
    }
    return nullptr;
}

QString texts_of(const QWidget* w) {
    QString out;
    for (const QLabel* l : w->findChildren<QLabel*>()) {
        out += l->text() + QLatin1Char('\n');
    }
    return out;
}

// ---- families and sheets ----

const fileem::bdd::Step id_means("the theme id {string} means {string}", [](World&, const StepArgs& a) {
    const std::string got(theme::id(theme::by_id(a.str(0))));
    expect(got == a.str(1), "\"" + a.str(0) + "\" means \"" + got + "\"");
});

const fileem::bdd::Step missing_id("a missing theme id means {string}", [](World& w, const StepArgs& a) {
    const std::string got(theme::id(theme::by_id(w.app_running() ? w.app().session().get("theme.name", "") : "")));
    expect(got == a.str(0), "a missing id means \"" + got + "\"");
});

const fileem::bdd::Step own_ids("every family is found by its own id: {string}", [](World&, const StepArgs& a) {
    std::vector<std::string> ids;
    for (theme::Family f : theme::kFamilies) {
        ids.emplace_back(theme::id(f));
        expect(theme::by_id(theme::id(f)) == f, std::string(theme::label(f)) + " is not found by its id");
    }
    expect(ids == split_names(a.str(0)), "the ids are " + join(ids));
});

const fileem::bdd::Step classic_none("Classic adds no theme style sheets", [](World&, const StepArgs&) {
    expect(theme::sheets(theme::Family::Classic, false).empty() && theme::sheets(theme::Family::Classic, true).empty(),
           "Classic adds sheets");
    themes::apply(theme::Family::Classic, false);
    expect(qApp->styleSheet() == themes::app_sheet(), "Classic's style sheet is more than the app's own");
});

const fileem::bdd::Step shape_and_colours(
    "every other family has one shape sheet and a {string} and a {string} colour sheet",
    [](World&, const StepArgs& a) {
        for (theme::Family f : theme::kFamilies) {
            if (f == theme::Family::Classic) {
                continue;
            }
            const std::string id(theme::id(f));
            const auto light = theme::sheets(f, false);
            const auto dark = theme::sheets(f, true);
            expect(light.size() == 2 && dark.size() == 2, id + " doesn't have two sheets per mode");
            expect(light[0] == dark[0] && light[0] == id + ".qss", id + "'s modes don't share one shape sheet");
            expect(light[1] == id + a.str(0) + ".colors" && dark[1] == id + a.str(1) + ".colors",
                   id + "'s colour sheets are " + light[1] + " and " + dark[1]);
            for (const std::string& name : {light[0], light[1], dark[1]}) {
                expect(!themes::resource(name).trimmed().isEmpty(), name + " is missing or empty");
            }
        }
    });

const fileem::bdd::Step sheets_load(
    "every family's style sheets load without parse warnings in light and dark mode", [](World&, const StepArgs&) {
        // positive control: a broken sheet is caught
        expect(!style_warnings(QStringLiteral("QWidget { color: ")).isEmpty(), "a broken sheet gives no warning");
        for (theme::Family f : theme::kFamilies) {
            for (const bool dark : {false, true}) {
                const auto names = theme::sheets(f, dark);
                if (names.size() == 2) {
                    std::vector<std::string> errors;
                    theme::parse_colors(themes::resource(names[1]).toStdString(), &errors);
                    expect(errors.empty(), names[1] + ": " + (errors.empty() ? "" : errors[0]));
                }
                const QStringList warnings = style_warnings(themes::style_sheet(f, dark));
                expect(warnings.isEmpty(), look(f, dark) + ": " + (warnings.isEmpty() ? "" : warnings[0].toStdString()));
            }
        }
    });

const fileem::bdd::Step tokens_defined(
    "for every family and mode every colour token used by its shape sheet is defined", [](World&, const StepArgs&) {
        for (theme::Family f : theme::kFamilies) {
            for (const bool dark : {false, true}) {
                const auto names = theme::sheets(f, dark);
                if (names.empty()) {
                    continue;
                }
                std::set<std::string> missing;
                themes::style_sheet(f, dark, &missing);
                std::vector<std::string> list(missing.begin(), missing.end());
                expect(missing.empty(), look(f, dark) + " lacks " + join(list));
                expect(!theme::tokens_used(themes::resource(names[0]).toStdString()).empty(),
                       names[0] + " uses no tokens");
            }
        }
    });

const fileem::bdd::Step contrast(
    "every text colour has a contrast ratio of at least 4.5 against its background in every family and mode",
    [](World&, const StepArgs&) {
        for (theme::Family f : theme::kFamilies) {
            for (const bool dark : {false, true}) {
                if (f == theme::Family::Classic) {
                    // the system's palette in light mode, Primer's colours in dark: its text on its base
                    const QPalette p = themes::palette(f, dark);
                    const QColor t = p.color(QPalette::Text);
                    const QColor b = p.color(QPalette::Base);
                    const double ratio = theme::contrast({t.red(), t.green(), t.blue(), 1.0},
                                                         {b.red(), b.green(), b.blue(), 1.0});
                    expect(ratio >= 4.5, look(f, dark) + ": text on base is " + std::to_string(ratio));
                    continue;
                }
                const auto low = theme::low_contrast(themes::colors(f, dark), dark, 4.5);
                expect(low.empty(), look(f, dark) + ": " + join(low));
            }
        }
    });

// ---- switching ----

const fileem::bdd::Step own_window("an open window with its own extra style sheet", [](World& w, const StepArgs&) {
    ThemeState& s = state(w);
    themes::apply(theme::Family::Classic, false);
    s.window = std::make_unique<QWidget>();
    s.own_sheet = QStringLiteral("QLabel { margin: 2px; }");
    s.window->setStyleSheet(s.own_sheet);
    new QLabel(QStringLiteral("own"), s.window.get());
    s.window->show();
    QApplication::processEvents();
});

QWidget& own(World& w) {
    ThemeState& s = state(w);
    expect(s.window != nullptr, "no window is open");
    expect(s.window->styleSheet() == s.own_sheet, "the window lost its own style sheet");
    return *s.window;
}

const fileem::bdd::Step pick("I pick {string}", [](World&, const StepArgs& a) { themes::apply(family(a.str(0))); });
const fileem::bdd::Step switch_dark("I switch to dark mode", [](World&, const StepArgs&) { themes::apply(true); });
const fileem::bdd::Step pick_light("I pick {string} and light mode",
                                   [](World&, const StepArgs& a) { themes::apply(family(a.str(0)), false); });

const fileem::bdd::Step restyled("the window is restyled with the Windows 11 light sheets and keeps its own sheet",
                                 [](World& w, const StepArgs&) {
                                     QWidget& win = own(w);
                                     expect_theme(theme::Family::Windows, false, &win);
                                 });
const fileem::bdd::Step still("the family is still {string} with the dark sheets", [](World& w, const StepArgs& a) {
    expect_theme(family(a.str(0)), true, &own(w));
});
const fileem::bdd::Step aurora_dark("the window shows Aurora dark", [](World& w, const StepArgs&) {
    expect_theme(theme::Family::Aurora, true, &own(w));
});
const fileem::bdd::Step only_app("only the app's own sheet is left", [](World& w, const StepArgs&) {
    QWidget& win = own(w);
    expect(themes::applied_sheets().empty(), "theme sheets are left");
    expect(qApp->styleSheet() == themes::app_sheet(), "the application's style sheet is more than the app's own");
    expect(win.styleSheet() == state(w).own_sheet, "the window lost its own sheet");
});

// ---- dialogs ----

const fileem::bdd::Step theme_is("the theme is {string} dark", [](World& w, const StepArgs& a) {
    const theme::Family f = family(a.str(0));
    themes::apply(f, true);
    if (w.app_running()) {
        w.app().main_window().collect_session();
    } else {  // the app that starts later restores it from its session
        Driver::edit_session(w.config_dir(), [f](fileem::Session& s) {
            s.put("theme.name", std::string(theme::id(f)));
            s.put_bool("theme.dark", true);
        });
    }
});

const fileem::bdd::Step dialog_opens("a dialog opens", [](World& w, const StepArgs&) {
    QWidget* owner = w.app_running() ? &w.app().main_window() : nullptr;
    state(w).dialog = fileem::ui::dialogs::info(owner, "A question", "Something to say");
    QApplication::processEvents();
});

QDialog& dialog(World& w) {
    QDialog* d = state(w).dialog.data();
    expect(d != nullptr && d->isVisible(), "no dialog is open");
    return *d;
}

const fileem::bdd::Step dialog_styled("it has the Adwaita dark styling", [](World& w, const StepArgs&) {
    expect_theme(theme::Family::Adwaita, true, &dialog(w));
});

const fileem::bdd::Step dialog_icon("it has the app icon", [](World& w, const StepArgs&) {
    const QIcon icon = dialog(w).windowIcon();
    expect(icon.availableSizes() == themes::app_icon().availableSizes() && !icon.availableSizes().isEmpty(),
           "the dialog's icon is not the app's (" + std::to_string(icon.availableSizes().size()) + " sizes)");
});

// ---- the palette button ----

const fileem::bdd::Step pick_palette("I pick {string} from the palette button", [](World& w, const StepArgs& a) {
    menu_item(w.app().main_window().theme_menu(), a.str(0))->trigger();
    w.app().wait_idle();
});

const fileem::bdd::Step uses_light("the main window uses the Windows 11 light styling", [](World& w, const StepArgs&) {
    expect_theme(theme::Family::Windows, false, &w.app().main_window());
});

const fileem::bdd::Step click_mode("I click the light/dark button", [](World& w, const StepArgs&) {
    QAction* a = w.app().main_window().toolbar_action(QStringLiteral("mode"));
    expect(a != nullptr && a->isEnabled(), "there is no light/dark button");
    a->trigger();
    w.app().wait_idle();
});

const fileem::bdd::Step uses_dark("the main window uses the Windows 11 dark styling and not the light one",
                                  [](World& w, const StepArgs&) {
                                      MainWindow& mw = w.app().main_window();
                                      expect_theme(theme::Family::Windows, true, &mw);
                                      expect(!qApp->styleSheet().contains(QStringLiteral("#f9f9f9")),
                                             "the light colours are still in the style sheet");
                                  });

const fileem::bdd::Step aurora_still_dark("the theme is Aurora, still dark", [](World& w, const StepArgs&) {
    expect_theme(theme::Family::Aurora, true, &w.app().main_window());
});

const fileem::bdd::Step open_palette("I open the palette menu", [](World& w, const StepArgs&) {
    state(w).menu = w.app().main_window().theme_menu();  // marked as on opening
});

QMenu& palette_menu(World& w) {
    expect(state(w).menu != nullptr, "the palette menu is not open");
    return *state(w).menu;
}

const fileem::bdd::Step marked("{string} and {string} are marked", [](World& w, const StepArgs& a) {
    for (const std::string& t : {a.str(0), a.str(1)}) {
        expect(menu_item(&palette_menu(w), t)->isChecked(), "\"" + t + "\" is not marked");
    }
});

const fileem::bdd::Step not_marked("{string} and {string} are not", [](World& w, const StepArgs& a) {
    for (const std::string& t : {a.str(0), a.str(1)}) {
        expect(!menu_item(&palette_menu(w), t)->isChecked(), "\"" + t + "\" is marked");
    }
});

// ---- About and the icon ----

const fileem::bdd::Step info_tooltip("the toolbar's info button's tooltip contains the app version",
                                     [](World& w, const StepArgs&) {
                                         QAction* a = w.app().main_window().toolbar_action(QStringLiteral("about"));
                                         expect(a != nullptr && a->isEnabled(), "there is no info button");
                                         const std::string tip = fileem::ui::utf8(a->toolTip());
                                         expect(tip.find(fileem::app_info::version()) != std::string::npos,
                                                "the tooltip says \"" + tip + "\"");
                                     });

const fileem::bdd::Step click_info("I click it", [](World& w, const StepArgs&) {
    w.app().main_window().toolbar_action(QStringLiteral("about"))->trigger();
    QApplication::processEvents();
});

void expect_about_text(const QString& text) {
    const auto has = [&](const QString& part, const std::string& what) {
        expect(text.contains(part), "the About text has no " + what + " (\"" + part.toStdString() + "\"):\n" +
                                        text.toStdString());
    };
    has(QString::fromStdString(std::string(fileem::app_info::version())), "version");
    has(QString::fromStdString(std::string(fileem::app_info::build_date())), "build date");
    has(QStringLiteral("Qt ") + QString::fromLatin1(qVersion()), "Qt version");
    has(QSysInfo::prettyProductName(), "operating system");
}

const fileem::bdd::Step about_shows("the About box shows the version, build date, Qt version and OS",
                                    [](World& w, const StepArgs&) {
                                        MainWindow& mw = w.app().main_window();
                                        expect(w.app().wait_until([&] { return about_box(mw) != nullptr; }),
                                               "the About box is not open");
                                        expect_about_text(texts_of(about_box(mw)));
                                    });

const fileem::bdd::Step about_starts("the About text starts with {string}", [](World&, const StepArgs& a) {
    // "<version>" and "<yyyy-mm-dd>" stand for the values; "\n" is a line break
    std::string pattern = a.str(0);
    std::string escaped;
    for (std::size_t i = 0; i < pattern.size(); ++i) {
        if (pattern.compare(i, 2, "\\n") == 0) {
            escaped += "\n";
            ++i;
        } else if (pattern.compare(i, 9, "<version>") == 0) {
            escaped += std::regex_replace(std::string(fileem::app_info::version()), std::regex(R"([.^$|()\[\]{}*+?\\])"),
                                          R"(\$&)");
            i += 8;
        } else if (pattern.compare(i, 12, "<yyyy-mm-dd>") == 0) {
            escaped += R"(\d{4}-\d{2}-\d{2})";
            i += 11;
        } else if (std::string(".^$|()[]{}*+?\\").find(pattern[i]) != std::string::npos) {
            escaped += std::string("\\") + pattern[i];
        } else {
            escaped += pattern[i];
        }
    }
    const std::string text = MainWindow::about_text().toStdString();
    expect(std::regex_search(text, std::regex("^" + escaped)), "the About text is:\n" + text);
});

const fileem::bdd::Step about_names("it names the Qt version and the operating system", [](World&, const StepArgs&) {
    expect_about_text(MainWindow::about_text());
});

const fileem::bdd::Step icon_sizes("the app icon loads in 8 sizes from 16 to 512 px, each exactly its size",
                                   [](World&, const StepArgs&) {
                                       const QIcon& icon = themes::app_icon();
                                       const QList<QSize> sizes = icon.availableSizes();
                                       expect(sizes.size() == 8, std::to_string(sizes.size()) + " sizes");
                                       for (int px : {16, 24, 32, 48, 64, 128, 256, 512}) {
                                           expect(sizes.contains(QSize(px, px)), "no " + std::to_string(px) + " px");
                                           const QPixmap p = icon.pixmap(QSize(px, px));
                                           expect(p.size() == QSize(px, px) && !p.isNull(),
                                                  "the " + std::to_string(px) + " px icon doesn't load at its size");
                                       }
                                   });

const fileem::bdd::Step icon_once("it is loaded only once", [](World&, const StepArgs&) {
    themes::app_icon();
    expect(themes::app_icon_loads() == 1, "loaded " + std::to_string(themes::app_icon_loads()) + " times");
});

const fileem::bdd::Step about_open("fileEm is showing <tmp> with the About box open", [](World& w, const StepArgs&) {
    show_folder(w, w.tmp());
    w.app().main_window().show_about();
    expect(w.app().wait_until([&] { return about_box(w.app().main_window()) != nullptr; }), "the About box didn't open");
});

// ---- stubs for later milestones: skipped up to the gate, pending after it ----

const fileem::bdd::Step launcher_entry("the install script's .desktop entry has StartupWMClass {string}",
                                       [](World& w, const StepArgs&) { needs_milestone(w, 16, "the packaging"); });

}  // namespace
