// Steps of spec/features/ui/preview.feature (M12): the preview pane, floating and docked.
#include <QApplication>
#include <QCloseEvent>
#include <QToolButton>
#include <QMenu>
#include <QMouseEvent>
#include <QPlainTextEdit>
#include <QTimer>
#include <QWheelEvent>
#include <QtTest/QTest>
#include <charconv>
#include <cmath>
#include <fstream>
#include <functional>

#include "../../fixtures/fixtures_qt.h"
#include "core/chars.h"
#include "core/fs_util.h"
#include "core/preview_zoom.h"
#include "ui/explorer_side.h"
#include "ui/file_table.h"
#include "ui/main_window.h"
#include "ui/preview_window.h"
#include "ui/search_window.h"
#include "ui/qt_text.h"
#include "ops_state.h"
#include "ui_common.h"

namespace {

namespace fs = std::filesystem;
namespace fixtures = fileem::fixtures;
using fileem::bdd::Driver;
using fileem::bdd::StepArgs;
using fileem::bdd::World;
using fileem::ui::PreviewPane;
using fileem::ui::PreviewWindow;
using namespace fileem::bdd::ui_steps;

struct PreviewState {
    int h_before = 0;  // the scroll bars before the last pan click
    int v_before = 0;
};

PreviewState& state(World& w) {
    return w.state<PreviewState>();
}

PreviewWindow& preview(World& w) {
    return w.app().main_window().preview();
}

PreviewPane& pane(World& w) {
    return preview(w).pane();
}

void write_bytes(const fs::path& p, const fixtures::Bytes& bytes) {
    fs::create_directories(p.parent_path());
    std::ofstream out(p, std::ios::binary);
    out.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
}

/// Waits until the wanted file's content arrived (the settle passed and the load ended).
void wait_loaded(World& w) {
    Driver& d = w.app();
    PreviewWindow& p = preview(w);
    expect(d.wait_until([&] { return !p.settling() && !p.loading(); }), "the preview never finished loading");
}

/// "1.25" as a number whatever the locale (std::stod reads a comma-decimal locale's "1.25" as 1).
double number(const std::string& text) {
    double v = 0;
    const auto r = fileem::chars::from_chars(text.data(), text.data() + text.size(), v);
    expect(r.ec == std::errc(), "\"" + text + "\" is not a number");
    return v;
}

QToolButton* button_labelled(World& w, const std::string& text) {
    if (!w.app_running() || !preview(w).enabled()) {
        return nullptr;
    }
    // the buttons are icons (Java's), found by what a user reads in their tooltip: all of it ("Zoom in"), its
    // first word ("Fit" for "Fit to window") or what it has in brackets ("100%" for "Actual size (100%)")
    for (QToolButton* b : pane(w).findChildren<QToolButton*>()) {
        if (!b->objectName().startsWith(QStringLiteral("preview-"))) {
            continue;
        }
        const std::string tip = fileem::ui::utf8(b->toolTip());
        if (tip == text || tip.rfind(text + " ", 0) == 0 || tip.find("(" + text + ")") != std::string::npos) {
            return b;
        }
    }
    return nullptr;
}

}  // namespace

namespace fileem::bdd::ui_steps {

bool click_preview_button(World& w, const std::string& text) {
    QToolButton* b = button_labelled(w, text);
    if (b == nullptr) {
        return false;
    }
    expect(b->isVisible(), "the \"" + text + "\" button is not shown");
    expect(b->isEnabled(), "the \"" + text + "\" button is disabled");
    state(w).h_before = pane(w).h_bar()->value();
    state(w).v_before = pane(w).v_bar()->value();
    QTest::mouseClick(b, Qt::LeftButton);
    w.app().wait_idle();
    return true;
}

}  // namespace fileem::bdd::ui_steps

namespace {

// ---- starting ----

const fileem::bdd::Step preview_on("fileEm is showing <tmp> with the preview on", [](World& w, const StepArgs&) {
    show_folder(w, w.tmp());
    Driver& d = w.app();
    d.press("F3");
    expect(d.wait_until([&] { return preview(w).enabled() && preview(w).isVisible(); }), "F3 did not show the preview");
});

const fileem::bdd::Step preview_docked("fileEm is showing <tmp> with the preview docked", [](World& w, const StepArgs&) {
    show_folder(w, w.tmp());
    Driver& d = w.app();
    d.press("F3");
    expect(d.wait_until([&] { return preview(w).enabled(); }), "F3 did not switch the preview on");
    QTest::mouseClick(pane(w).button(QStringLiteral("preview-dock")), Qt::LeftButton);
    expect(d.wait_until([&] { return preview(w).docked(); }), "the dock button did not dock the preview");
});

// ---- on and off ----

const fileem::bdd::Step is_off("the preview is off", [](World& w, const StepArgs&) {
    Driver& d = w.app();
    expect(d.wait_until([&] { return !preview(w).enabled() && !preview(w).isVisible(); }),
           "the preview is on or its window shows");
    expect(d.main_window().outer_splitter()->indexOf(&pane(w)) < 0, "the pane is docked");
});

const fileem::bdd::Step shown_pressed("the preview window is shown and the toolbar button is pressed",
                                      [](World& w, const StepArgs&) {
                                          Driver& d = w.app();
                                          expect(d.wait_until([&] { return preview(w).isVisible() && preview(w).enabled(); }),
                                                 "the preview window is not shown");
                                          expect(d.main_window().toolbar_action(QStringLiteral("preview"))->isChecked(),
                                                 "the toolbar button is not pressed");
                                      });

const fileem::bdd::Step shown("the preview window is shown", [](World& w, const StepArgs&) {
    Driver& d = w.app();
    expect(d.wait_until([&] { return preview(w).isVisible() && preview(w).enabled(); }),
           "the preview window is not shown");
});

const fileem::bdd::Step click_toolbar("I click the toolbar's preview button", [](World& w, const StepArgs&) {
    Driver& d = w.app();
    auto* button = qobject_cast<QToolButton*>(
        d.main_window().toolbar()->widgetForAction(d.main_window().toolbar_action(QStringLiteral("preview"))));
    expect(button != nullptr, "the toolbar has no preview button");
    QTest::mouseClick(button, Qt::LeftButton);
    d.wait_idle();
});

const fileem::bdd::Step close_window("I close the preview window", [](World& w, const StepArgs&) {
    preview(w).windowHandle()->close();  // the window system's close, like the title bar's button
    w.app().wait_idle();
});

const fileem::bdd::Step off_and_unpressed("the preview is off and the toolbar button is not pressed",
                                          [](World& w, const StepArgs&) {
                                              Driver& d = w.app();
                                              expect(d.wait_until([&] { return !preview(w).enabled() && !preview(w).isVisible(); }),
                                                     "the preview is still on");
                                              expect(!d.main_window().toolbar_action(QStringLiteral("preview"))->isChecked(),
                                                     "the toolbar button is still pressed");
                                          });

const fileem::bdd::Step f3_escape("I press {string} and then {string} in the preview window",
                                  [](World& w, const StepArgs& a) {
                                      Driver& d = w.app();
                                      d.press(a.str(0));
                                      expect(d.wait_until([&] { return preview(w).isVisible(); }), "the window did not show");
                                      d.press_in(preview(w), a.str(1));
                                      d.wait_idle();
                                  });

// ---- pictures ----

const fileem::bdd::Step png_file("a {int}\xC3\x97{int} PNG {string}", [](World& w, const StepArgs& a) {
    write_bytes(w.path(a.str(2)), fixtures::png(static_cast<int>(a.integer(0)), static_cast<int>(a.integer(1)), 0, 128, 255));
});

const fileem::bdd::Step fitted("the image is fitted with a zoom below 1", [](World& w, const StepArgs&) {
    Driver& d = w.app();
    expect(d.wait_until([&] { return pane(w).content() == PreviewPane::Content::Image; }), "no image is shown");
    expect(pane(w).fitting() && pane(w).zoom() < 1, "the zoom is " + std::to_string(pane(w).zoom()));
});

const fileem::bdd::Step zoom_is("the zoom is {float}", [](World& w, const StepArgs& a) {
    Driver& d = w.app();
    wait_loaded(w);
    d.wait_idle();
    const double want = number(a.str(0));
    expect(std::abs(pane(w).zoom() - want) < 1e-9, "the zoom is " + std::to_string(pane(w).zoom()));
});

const fileem::bdd::Step click_two("I click {string} and {string}", [](World& w, const StepArgs& a) {
    expect(click_preview_button(w, a.str(0)), "no button \"" + a.str(0) + "\"");
    const int h = state(w).h_before;
    const int v = state(w).v_before;
    expect(click_preview_button(w, a.str(1)), "no button \"" + a.str(1) + "\"");
    state(w).h_before = h;  // both clicks count: the view must have moved since before the first
    state(w).v_before = v;
});

/// Drags the picture by (dx, dy) with the left button, as a hand moving it; remembers the scroll bars before.
void drag_picture(World& w, int dx, int dy) {
    Driver& d = w.app();
    wait_loaded(w);
    QWidget* canvas = pane(w).findChild<QWidget*>(QStringLiteral("preview-canvas"));
    expect(canvas != nullptr && canvas->isVisible(), "no picture is shown");
    state(w).h_before = pane(w).h_bar()->value();
    state(w).v_before = pane(w).v_bar()->value();
    // start in the middle of what shows, so the press lands on the picture
    const QPoint from = canvas->visibleRegion().boundingRect().center();
    const QPoint to = from + QPoint(dx, dy);
    QTest::mousePress(canvas, Qt::LeftButton, Qt::NoModifier, from);
    QMouseEvent move(QEvent::MouseMove, QPointF(to), canvas->mapToGlobal(QPointF(to)), Qt::NoButton, Qt::LeftButton,
                     Qt::NoModifier);
    QCoreApplication::sendEvent(canvas, &move);
    QTest::mouseRelease(canvas, Qt::LeftButton, Qt::NoModifier, to);
    d.wait_idle();
}

const fileem::bdd::Step drag_left_up("I drag the picture to the left and up", [](World& w, const StepArgs&) {
    drag_picture(w, -60, -40);
});

const fileem::bdd::Step drag_right("I drag the picture to the right", [](World& w, const StepArgs&) {
    drag_picture(w, 40, 0);
});

const fileem::bdd::Step moved_right_down("the view moved right and down", [](World& w, const StepArgs&) {
    expect(pane(w).h_bar()->value() > state(w).h_before, "the view did not move right");
    expect(pane(w).v_bar()->value() > state(w).v_before, "the view did not move down");
});

const fileem::bdd::Step moved_left("the view moved back left", [](World& w, const StepArgs&) {
    expect(pane(w).h_bar()->value() < state(w).h_before, "the view did not move left");
});

const fileem::bdd::Step wheel_ctrl("I turn the wheel up with Ctrl held over the image", [](World& w, const StepArgs&) {
    Driver& d = w.app();
    expect(d.wait_until([&] { return pane(w).content() == PreviewPane::Content::Image; }), "no image is shown");
    QWidget* v = pane(w).image_viewport();
    const QPoint pos = v->rect().center();
    QWheelEvent e(QPointF(pos), QPointF(v->mapToGlobal(pos)), QPoint(), QPoint(0, 120), Qt::NoButton,
                  Qt::ControlModifier, Qt::NoScrollPhase, false);
    QCoreApplication::sendEvent(v, &e);
    d.wait_idle();
});

// ---- text and messages ----

const fileem::bdd::Step nul_file("a file {string} with NUL bytes", [](World& w, const StepArgs& a) {
    write_bytes(w.path(a.str(0)), {0, 1, 2, 3});
});

const fileem::bdd::Step shows_text("the preview shows the text {string}", [](World& w, const StepArgs& a) {
    expect(w.app().wait_until([&] { return fileem::ui::utf8(pane(w).text()) == a.str(0); }),
           "the preview shows \"" + fileem::ui::utf8(pane(w).text()) + "\"");
});

const fileem::bdd::Step zoom_font("the zoom is {float} and the text font is {int}% bigger", [](World& w, const StepArgs& a) {
    wait_loaded(w);
    expect(std::abs(pane(w).zoom() - number(a.str(0))) < 1e-9, "the zoom is " + std::to_string(pane(w).zoom()));
    const double ratio = pane(w).text_point_size() / fileem::preview_view::TEXT_POINTS;
    expect(std::abs(ratio - (1 + a.integer(1) / 100.0)) < 0.005, "the font is " + std::to_string(ratio) + " times as big");
});

const fileem::bdd::Step message_not_text("the preview shows a message instead of text", [](World& w, const StepArgs&) {
    expect(w.app().wait_until([&] {
        return pane(w).content() == PreviewPane::Content::Message &&
               fileem::ui::utf8(pane(w).message()).find("No preview available") != std::string::npos;
    }),
           "the preview says \"" + fileem::ui::utf8(pane(w).message()) + "\"");
    expect(pane(w).text().isEmpty(), "text shows");
});

const fileem::bdd::Step folder_details("the preview shows the folder's details", [](World& w, const StepArgs&) {
    expect(w.app().wait_until([&] {
        const std::string m = fileem::ui::utf8(pane(w).message());
        return pane(w).content() == PreviewPane::Content::Message && m.find("sub") != std::string::npos &&
               m.find("Folder") != std::string::npos;
    }),
           "the preview says \"" + fileem::ui::utf8(pane(w).message()) + "\"");
});

const fileem::bdd::Step long_text("a file {string} of {int} bytes of text", [](World& w, const StepArgs& a) {
    std::string text;
    int line = 0;
    while (static_cast<long>(text.size()) < a.integer(1)) {
        text += "line " + std::to_string(line++) + " of the long text\n";
    }
    text.resize(static_cast<std::size_t>(a.integer(1)), 'x');
    write_file(w.path(a.str(0)), text);
});

const fileem::bdd::Step whole_text("the preview shows all of {string}", [](World& w, const StepArgs& a) {
    Driver& d = w.app();
    const std::string file = read_whole_file(w.path(a.str(0)));
    expect(file.size() > 256 * 1024, "the file is not longer than the first read");
    expect(d.wait_until([&] { return fileem::ui::utf8(pane(w).text()) == file; }),
           "the text shown has " + std::to_string(fileem::ui::utf8(pane(w).text()).size()) + " of " +
               std::to_string(file.size()) + " bytes");
});

// ---- quick selection ----

const fileem::bdd::Step select_quickly("I select {string}, {string} and {string} within 50 ms",
                                       [](World& w, const StepArgs& a) {
                                           Driver& d = w.app();
                                           // no event loop in between: the settle timer never gets to fire
                                           for (std::size_t i = 0; i < 3; ++i) {
                                               d.table().select_only(d.row_of(a.str(i)));
                                           }
                                       });

const fileem::bdd::Step shows_name("the preview shows {string}", [](World& w, const StepArgs& a) {
    Driver& d = w.app();
    expect(d.wait_until([&] { return !preview(w).settling() && !preview(w).loading(); }), "the preview did not settle");
    const auto& entry = preview(w).shown();
    expect(entry && entry->name() == a.str(0), "the preview shows " + (entry ? entry->name() : std::string("nothing")));
    expect(d.wait_until([&] { return pane(w).content() == PreviewPane::Content::Text; }), "no text is shown");
});

const fileem::bdd::Step never_loaded("{string} and {string} were never loaded", [](World& w, const StepArgs& a) {
    for (const fs::path& p : preview(w).loads()) {
        expect(p.filename() != a.str(0) && p.filename() != a.str(1), p.filename().string() + " was loaded");
    }
    expect(!preview(w).loads().empty(), "nothing was loaded");
});

// ---- other picture formats ----

const fileem::bdd::Step psd_file("a 2\xC3\x97" "2 red raw RGB Photoshop file {string}", [](World& w, const StepArgs& a) {
    fixtures::Psd psd;
    psd.width = 2;
    psd.height = 2;
    psd.planes = {fixtures::plane(2, 2, [](int, int) { return 255; }), fixtures::plane(2, 2, [](int, int) { return 0; }),
                  fixtures::plane(2, 2, [](int, int) { return 0; })};
    write_bytes(w.path(a.str(0)), fixtures::psd(psd));
});

const fileem::bdd::Step shows_red("the preview shows a 2\xC3\x97" "2 red image", [](World& w, const StepArgs&) {
    expect(w.app().wait_until([&] { return pane(w).content() == PreviewPane::Content::Image; }), "no image is shown");
    const QImage& img = pane(w).image();
    expect(img.width() == 2 && img.height() == 2, "the image is " + std::to_string(img.width()) + "x" + std::to_string(img.height()));
    const QColor c = img.pixelColor(1, 1);
    expect(c.red() > 200 && c.green() < 50 && c.blue() < 50, "the image is not red");
});

const fileem::bdd::Step raw_file("a raw {string} whose embedded 60\xC3\x97" "40 JPEG is red on its left half, with orientation 6",
                                 [](World& w, const StepArgs& a) {
                                     write_bytes(w.path(a.str(0)),
                                                 fixtures::cr2(fixtures::jpeg(60, 40), fixtures::jpeg(16, 12), 6));
                                 });

const fileem::bdd::Step shows_size("the preview shows a {int}\xC3\x97{int} image", [](World& w, const StepArgs& a) {
    Driver& d = w.app();
    expect(d.wait_until([&] { return pane(w).content() == PreviewPane::Content::Image; }), "no image is shown");
    const QImage& img = pane(w).image();
    expect(std::abs(img.width() - a.integer(0)) <= 1 && std::abs(img.height() - a.integer(1)) <= 1,
           "the image is " + std::to_string(img.width()) + "x" + std::to_string(img.height()));
});

const fileem::bdd::Step top_red("its top half is red and its bottom half black", [](World& w, const StepArgs&) {
    const QImage& img = pane(w).image();
    const QColor top = img.pixelColor(20, 5);
    const QColor bottom = img.pixelColor(20, 55);
    expect(top.red() > 200 && top.blue() < 60, "the top is not red");
    expect(bottom.red() < 60, "the bottom is not black");
});

const fileem::bdd::Step j2k_and_ppm("the OpenJPEG file {string} and a 2\xC3\x97" "1 PPM {string} of green then white",
                                    [](World& w, const StepArgs& a) {
                                        fs::copy_file(fs::path(FILEEM_TEST_DATA) / "jpeg2000" / a.str(0), w.path(a.str(0)));
                                        write_bytes(w.path(a.str(1)), fixtures::netpbm("P6 2 1 255\n", {0, 255, 0, 255, 255, 255}));
                                    });

const fileem::bdd::Step shows_j2k("the preview shows a {int}-pixel-wide image, red at ({int},{int}) and blue at ({int},{int})",
                                  [](World& w, const StepArgs& a) {
                                      Driver& d = w.app();
                                      expect(d.wait_until([&] { return pane(w).content() == PreviewPane::Content::Image; }),
                                             "no image is shown");
                                      const QImage& img = pane(w).image();
                                      expect(img.width() == a.integer(0), "the image is " + std::to_string(img.width()) + " px wide");
                                      const QColor red = img.pixelColor(static_cast<int>(a.integer(1)), static_cast<int>(a.integer(2)));
                                      const QColor blue = img.pixelColor(static_cast<int>(a.integer(3)), static_cast<int>(a.integer(4)));
                                      expect(red.red() > 200 && red.green() < 60 && red.blue() < 60, "the left is not red");
                                      expect(blue.blue() > 200 && blue.red() < 60 && blue.green() < 60, "the right is not blue");
                                  });

const fileem::bdd::Step shows_ppm("the preview's pixel ({int},{int}) is green and ({int},{int}) white", [](World& w, const StepArgs& a) {
    // the previous file's picture is still shown until this one's arrives: wait for a 2-pixel-wide one
    expect(w.app().wait_until([&] { return pane(w).content() == PreviewPane::Content::Image && pane(w).image().width() == 2; }),
           "the PPM is not shown");
    const QImage& img = pane(w).image();
    const QColor g = img.pixelColor(static_cast<int>(a.integer(0)), static_cast<int>(a.integer(1)));
    const QColor wh = img.pixelColor(static_cast<int>(a.integer(2)), static_cast<int>(a.integer(3)));
    expect(g.green() > 200 && g.red() < 60 && g.blue() < 60, "the first pixel is not green");
    expect(wh.red() > 200 && wh.green() > 200 && wh.blue() > 200, "the second pixel is not white");
});

const fileem::bdd::Step dng_file("a DNG {string} without an embedded JPEG", [](World& w, const StepArgs& a) {
    write_bytes(w.path(a.str(0)), fixtures::tiff(false, 42, {fixtures::Ifd().short_value(0x103, 1)}));
});

const fileem::bdd::Step no_preview("the preview says there is no preview and shows the file's details",
                                   [](World& w, const StepArgs&) {
                                       expect(w.app().wait_until([&] {
                                           const std::string m = fileem::ui::utf8(pane(w).message());
                                           return pane(w).content() == PreviewPane::Content::Message &&
                                                  m.find("no embedded preview") != std::string::npos;
                                       }),
                                              "the preview says \"" + fileem::ui::utf8(pane(w).message()) + "\"");
                                       const std::string m = fileem::ui::utf8(pane(w).message());
                                       expect(m.find("merged.dng") != std::string::npos, "the file's name is missing");
                                       expect(m.find("\n" + preview(w).shown()->type()) != std::string::npos, "the file's type is missing");
                                   });

// ---- docking ----

const fileem::bdd::Step close_hidden("the preview's close button is hidden", [](World& w, const StepArgs&) {
    expect(!pane(w).button(QStringLiteral("preview-close"))->isVisibleTo(&pane(w)), "the close button shows");
});

const fileem::bdd::Step click_dock("I click the preview's dock button", [](World& w, const StepArgs&) {
    QTest::mouseClick(pane(w).button(QStringLiteral("preview-dock")), Qt::LeftButton);
    w.app().wait_idle();
});

const fileem::bdd::Step click_dock_again("I click the preview's dock button again", [](World& w, const StepArgs&) {
    QTest::mouseClick(pane(w).button(QStringLiteral("preview-dock")), Qt::LeftButton);
    w.app().wait_idle();
});

bool docked_in_main(World& w) {
    Driver& d = w.app();
    return preview(w).docked() && preview(w).enabled() && d.main_window().outer_splitter()->indexOf(&pane(w)) == 1 &&
           pane(w).isVisible() && pane(w).window() == &d.main_window();
}

const fileem::bdd::Step docked_with_close("the preview is docked in the main window with a close button",
                                          [](World& w, const StepArgs&) {
                                              expect(w.app().wait_until([&] { return docked_in_main(w); }), "the preview is not docked");
                                              expect(pane(w).button(QStringLiteral("preview-close"))->isVisibleTo(&pane(w)),
                                                     "the close button is hidden");
                                          });

const fileem::bdd::Step window_hidden("the preview window is hidden", [](World& w, const StepArgs&) {
    expect(!preview(w).isVisible(), "the preview window shows");
});

const fileem::bdd::Step floats("the preview floats in its own window", [](World& w, const StepArgs&) {
    Driver& d = w.app();
    expect(d.wait_until([&] {
        return !preview(w).docked() && preview(w).enabled() && preview(w).isVisible() && pane(w).window() == &preview(w) &&
               d.main_window().outer_splitter()->indexOf(&pane(w)) < 0;
    }),
           "the preview does not float");
});

const fileem::bdd::Step dock_and_close("I dock it and click its close button", [](World& w, const StepArgs&) {
    Driver& d = w.app();
    QTest::mouseClick(pane(w).button(QStringLiteral("preview-dock")), Qt::LeftButton);
    expect(d.wait_until([&] { return docked_in_main(w); }), "the preview did not dock");
    QTest::mouseClick(pane(w).button(QStringLiteral("preview-close")), Qt::LeftButton);
    d.wait_idle();
});

const fileem::bdd::Step docked_hidden_window("the preview is docked and the preview window is hidden",
                                             [](World& w, const StepArgs&) {
                                                 expect(w.app().wait_until([&] { return docked_in_main(w); }),
                                                        "the preview is not docked after the restart");
                                                 expect(!preview(w).isVisible(), "the preview window shows");
                                             });

// ---- the window's size ----

const fileem::bdd::Step make_wide("I make the preview window {int} px wide", [](World& w, const StepArgs& a) {
    preview(w).resize(static_cast<int>(a.integer(0)), 500);
    w.app().wait_idle();
});

const fileem::bdd::Step wide_again("the preview window is shown and more than {int} px wide", [](World& w, const StepArgs& a) {
    Driver& d = w.app();
    expect(d.wait_until([&] { return preview(w).isVisible(); }), "the preview window is not shown after the restart");
    expect(preview(w).width() > a.integer(0), "the preview window is " + std::to_string(preview(w).width()) + " px wide");
});

// ---- keys ----

const fileem::bdd::Step select_and_press("I select {string} and press {string}", [](World& w, const StepArgs& a) {
    Driver& d = w.app();
    if (fileem::ui::SearchWindow* sw = current_search(w)) {  // the search window's results
        const int row = sw->row_of(a.str(0));
        expect(row >= 0, "no result \"" + a.str(0) + "\"");
        sw->select_rows({row});
        sw->activateWindow();
        sw->table()->setFocus();
        d.press_in(*sw, a.str(1));
        d.wait_idle();
        return;
    }
    d.select_names({a.str(0)});
    d.press(a.str(1));
    d.wait_idle();
});

// ---- checking and formatting (C++ only, spec/features/ui/preview_text_check.feature) ----

const fileem::bdd::Step file_doc("a file {string} containing:", [](World& w, const StepArgs& a) {
    expect(a.doc_string != nullptr, "the step needs the text below it");
    const fs::path p = w.path(a.str(0));
    fs::create_directories(p.parent_path());
    std::ofstream(p, std::ios::binary) << *a.doc_string;
});

const fileem::bdd::Step file_contains_doc("the file {string} contains:", [](World& w, const StepArgs& a) {
    expect(a.doc_string != nullptr, "the step needs the text below it");
    const fs::path p = w.path(a.str(0));
    std::string content;
    // the save is a job: wait for it
    const bool same = w.app().wait_until([&] {
        content = fileem::bdd::read_all(p);
        return content == *a.doc_string;
    });
    expect(same, "the file \"" + a.str(0) + "\" contains:\n" + content);
});

QString check_text(World& w) {
    return pane(w).checked() ? pane(w).check_text() : QString();
}

// (the messages are made after waiting: the order a call's arguments are evaluated in is not fixed)
const fileem::bdd::Step check_says("the preview's check says {string}", [](World& w, const StepArgs& a) {
    const QString want = fileem::ui::qstr(a.str(0));
    // the check as it is now, without a note after it
    const bool ok =
        w.app().wait_until([&] { return check_text(w).section(QStringLiteral("  \u00b7  "), 0, 0) == want; });
    expect(ok, "the check says \"" + fileem::ui::utf8(pane(w).check_text()) + "\" for the text \"" +
                   fileem::ui::utf8(pane(w).text()) + "\"");
});

const fileem::bdd::Step check_ends("the preview's check ends with {string}", [](World& w, const StepArgs& a) {
    const QString want = fileem::ui::qstr(a.str(0));
    const bool ok = w.app().wait_until([&] { return pane(w).check_text().endsWith(want); });
    expect(ok, "the check says \"" + fileem::ui::utf8(pane(w).check_text()) + "\"");
});

const fileem::bdd::Step no_check("the preview has no check and no format button", [](World& w, const StepArgs&) {
    wait_loaded(w);
    w.app().wait_idle();
    expect(pane(w).check_text().isEmpty(), "the check says \"" + fileem::ui::utf8(pane(w).check_text()) + "\"");
    expect(!pane(w).button(QStringLiteral("preview-format"))->isVisible(), "the format button shows");
});

const fileem::bdd::Step text_is("the preview's text is:", [](World& w, const StepArgs& a) {
    expect(a.doc_string != nullptr, "the step needs the text below it");
    const QString want = fileem::ui::qstr(*a.doc_string);
    const bool ok = w.app().wait_until([&] { return pane(w).text() == want; });
    expect(ok, "the preview shows:\n" + fileem::ui::utf8(pane(w).text()));
});

// as a user does it: a click on the button opens its menu (which runs its own event loop), a click on the item
const fileem::bdd::Step choose_format("I choose {string} from the preview's format menu", [](World& w,
                                                                                             const StepArgs& a) {
    Driver& d = w.app();
    wait_loaded(w);
    QToolButton* b = pane(w).button(QStringLiteral("preview-format"));
    expect(d.wait_until([&] { return b->isVisible() && b->isEnabled() && pane(w).checked(); }),
           "the format button is not shown or not enabled");
    const QString item = fileem::ui::qstr(a.str(0));
    bool found = false;
    bool enabled = false;
    QString items;
    int tries = 0;
    std::function<void()> pick = [&] {
        auto* menu = qobject_cast<QMenu*>(QApplication::activePopupWidget());
        if (menu == nullptr) {
            if (++tries < 200) {
                QTimer::singleShot(10, pick);
            }
            return;
        }
        for (QAction* action : menu->actions()) {
            items += QStringLiteral("\"") + action->text() + QStringLiteral("\" ");
            if (action->text() == item) {
                found = true;
                enabled = action->isEnabled();
                if (enabled) {
                    QTest::mouseClick(menu, Qt::LeftButton, Qt::NoModifier, menu->actionGeometry(action).center());
                    return;
                }
            }
        }
        menu->close();
    };
    QTimer::singleShot(10, pick);
    QTest::mouseClick(b, Qt::LeftButton);
    d.wait_idle();
    expect(tries < 200, "the format button opened no menu");
    expect(found, "the menu has no \"" + a.str(0) + "\", only " + fileem::ui::utf8(items));
    expect(enabled, "\"" + a.str(0) + "\" is disabled");
});

QPlainTextEdit& text_edit(World& w) {
    auto* t = pane(w).findChild<QPlainTextEdit*>(QStringLiteral("preview-text"));
    expect(t != nullptr, "no text in the preview");
    return *t;
}

const fileem::bdd::Step start_edit("I edit the previewed file", [](World& w, const StepArgs&) {
    wait_loaded(w);
    QToolButton* b = pane(w).button(QStringLiteral("preview-edit"));
    const bool ok =
        w.app().wait_until([&] { return b->isVisible() && b->isEnabled() && b->toolTip() == QStringLiteral("Edit"); });
    expect(ok, "the file can't be edited: " + fileem::ui::utf8(b->toolTip()));
    QTest::mouseClick(b, Qt::LeftButton);
    w.app().wait_idle();
    expect(pane(w).editing(), "the Edit button did not start editing");
});

const fileem::bdd::Step type_at_end("I type {string} at the end of the preview's text", [](World& w,
                                                                                          const StepArgs& a) {
    expect(pane(w).editing(), "the text is not being edited");
    QPlainTextEdit& t = text_edit(w);
    t.setFocus(Qt::OtherFocusReason);
    t.moveCursor(QTextCursor::End);
    for (const char c : a.str(0)) {
        QTest::keyClick(&t, c);
    }
    w.app().wait_idle();
});

const fileem::bdd::Step press_in_text("I press {string} in the preview's text", [](World& w, const StepArgs& a) {
    QPlainTextEdit& t = text_edit(w);
    t.setFocus(Qt::OtherFocusReason);
    t.window()->activateWindow();
    w.app().press_in(*t.window(), a.str(0));
    w.app().wait_idle();
});

}  // namespace
