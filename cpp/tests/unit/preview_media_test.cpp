// The preview's turning pictures, videos and 3D models, inside a real main window (preview_fixture.h).
#include <QApplication>
#include <QCoreApplication>
#include <QLabel>
#include <QMediaPlayer>
#include <QMouseEvent>
#include <QSet>
#include <QTest>
#include <QToolButton>
#include <QWheelEvent>
#include <QWindow>
#include <algorithm>
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <cmath>
#include <cstdio>

#include "core/fs_util.h"
#include "core/model3mf.h"
#include "core/preview_lines.h"
#include "core/preview_text.h"
#include "core/preview_zoom.h"
#include "preview_fixture.h"
#include "ui/dialogs.h"
#include "ui/mdi.h"
#include "ui/model_view.h"
#include "ui/themes.h"
#include "ui/video_view.h"

#include <unistd.h>

using namespace fileem;
using fileem::testing::TempDir;
using ui::PreviewPane;
using namespace fileem::preview_tests;
namespace fs = std::filesystem;
namespace pv = fileem::preview_view;

TEST_CASE("the picture turns left and right in the preview; Save is offered only while it is turned", "[ui][qt][preview]") {
    Fixture f;
    write_bytes(f.dir / "a.png", fixtures::png(40, 20, 10, 20, 30));
    write_bytes(f.dir / "b.png", fixtures::png(10, 30, 1, 2, 3));
    f.start();
    f.on();
    f.select("a.png");
    REQUIRE(wait_for([&] { return f.pane().content() == PreviewPane::Content::Image; }));
    QToolButton* left = f.pane().button(QStringLiteral("preview-rotate-left"));
    QToolButton* right = f.pane().button(QStringLiteral("preview-rotate-right"));
    QToolButton* save = f.pane().button(QStringLiteral("preview-save"));
    REQUIRE(left != nullptr);
    REQUIRE(right != nullptr);
    REQUIRE(save != nullptr);
    CHECK(left->isVisibleTo(&f.pane()));  // shown for pictures only
    CHECK(save->isVisibleTo(&f.pane()));
    CHECK(left->isEnabled());
    CHECK(right->isEnabled());
    CHECK_FALSE(save->isEnabled());

    QTest::mouseClick(right, Qt::LeftButton);
    CHECK(f.pane().rotation() == 1);
    CHECK(f.pane().image().size() == QSize(20, 40));
    CHECK(save->isEnabled());
    QTest::mouseClick(left, Qt::LeftButton);
    CHECK(f.pane().rotation() == 0);
    CHECK(f.pane().image().size() == QSize(40, 20));
    CHECK_FALSE(save->isEnabled());  // back as the file is: nothing to save
    QTest::mouseClick(left, Qt::LeftButton);
    CHECK(f.pane().rotation() == 3);
    CHECK(save->isEnabled());

    // another file shows as it is: the turn of the last one is dropped
    f.select("b.png");
    REQUIRE(wait_for([&] { return f.pane().image().size() == QSize(10, 30); }));
    CHECK(f.pane().rotation() == 0);
    CHECK_FALSE(save->isEnabled());
}

TEST_CASE("saving a turned picture writes the file turned, in one step", "[ui][qt][preview]") {
    Fixture f;
    fs::create_directories(f.dir);
    write_two_pixels(f.dir / "two.png", "png");
    f.start();
    f.on();
    f.select("two.png");
    REQUIRE(wait_for([&] { return f.pane().content() == PreviewPane::Content::Image; }));
    QTest::mouseClick(f.pane().button(QStringLiteral("preview-rotate-right")), Qt::LeftButton);
    QToolButton* save = f.pane().button(QStringLiteral("preview-save"));
    REQUIRE(save->isEnabled());
    QTest::mouseClick(save, Qt::LeftButton);
    REQUIRE(wait_for([&] { return !f.preview().saving(); }));
    const QImage saved(QString::fromStdString((f.dir / "two.png").string()));
    REQUIRE(saved.size() == QSize(1, 2));
    CHECK(saved.pixel(0, 0) == qRgb(255, 0, 0));  // clockwise: the left pixel is on top
    CHECK(saved.pixel(0, 1) == qRgb(0, 0, 255));
    CHECK(part_files(f.dir) == 0);
    CHECK(f.pane().rotation() == 0);  // what shows is the file now
    CHECK_FALSE(save->isEnabled());
    CHECK(visible_dialog() == nullptr);
}

TEST_CASE("a picture type that can't be saved turned still turns; its Save says why", "[ui][qt][preview]") {
    Fixture f;
    fs::create_directories(f.dir);
    write_two_pixels(f.dir / "two.ppm", "ppm");
    f.start();
    f.on();
    f.select("two.ppm");
    REQUIRE(wait_for([&] { return f.pane().content() == PreviewPane::Content::Image; }));
    QTest::mouseClick(f.pane().button(QStringLiteral("preview-rotate-right")), Qt::LeftButton);
    CHECK(f.pane().rotation() == 1);
    QToolButton* save = f.pane().button(QStringLiteral("preview-save"));
    CHECK_FALSE(save->isEnabled());
    CHECK(save->toolTip().contains(QStringLiteral("JPEG, PNG and BMP")));
}

TEST_CASE("the image information: a summary next to its button, the details in a popup", "[ui][qt][preview]") {
    Fixture f;
    write_bytes(f.dir / "a.png", fixtures::png(40, 20, 10, 20, 30));
    write(f.dir / "notes.txt", "text");
    f.start();
    f.on();
    f.select("a.png");
    REQUIRE(wait_for([&] { return f.pane().content() == PreviewPane::Content::Image; }));
    QToolButton* info = f.pane().button(QStringLiteral("preview-info"));
    REQUIRE(info != nullptr);
    CHECK(info->isVisible());
    CHECK(f.pane().info_summary().startsWith(QStringLiteral("40 × 20 · PNG · ")));
    auto* summary = f.pane().findChild<QLabel*>(QStringLiteral("preview-summary"));
    REQUIRE(summary != nullptr);
    CHECK(summary->isVisible());
    CHECK(summary->textFormat() == Qt::PlainText);
    // one row on the left: the tools, then the information button and its summary; no pan buttons
    QToolButton* zoom_out = f.pane().button(QStringLiteral("preview-zoom-out"));
    QToolButton* save = f.pane().button(QStringLiteral("preview-save"));
    CHECK(zoom_out->x() < 20);
    CHECK(info->x() > save->x());
    CHECK(summary->x() > info->x());
    for (QWidget* w : {static_cast<QWidget*>(save), static_cast<QWidget*>(info), static_cast<QWidget*>(summary)}) {
        CHECK(std::abs(w->mapTo(&f.pane(), w->rect().center()).y() - zoom_out->mapTo(&f.pane(), zoom_out->rect().center()).y()) <= 2);
    }
    CHECK(f.pane().button(QStringLiteral("preview-pan-left")) == nullptr);

    QTest::mouseClick(info, Qt::LeftButton);
    REQUIRE(wait_for([&] { return f.pane().info_popup() != nullptr && f.pane().info_popup()->isVisible(); }));
    QStringList texts;
    for (QLabel* l : f.pane().info_popup()->findChildren<QLabel*>()) {
        texts << l->text();
    }
    CHECK(texts.contains(QStringLiteral("Dimensions")));
    CHECK(texts.contains(QStringLiteral("40 × 20 pixels (0.0 megapixels)")));
    CHECK(texts.contains(QStringLiteral("File size")));
    f.pane().info_popup()->close();

    // text has no image information, and nothing to turn
    f.select("notes.txt");
    REQUIRE(wait_for([&] { return f.pane().content() == PreviewPane::Content::Text; }));
    CHECK_FALSE(info->isVisible());
    CHECK(f.pane().info_summary().isEmpty());
    CHECK_FALSE(f.pane().button(QStringLiteral("preview-rotate-right"))->isEnabled());
    // asked for 2026-12-08: no rotate or save-turned buttons at all for text, only for pictures
    CHECK_FALSE(f.pane().button(QStringLiteral("preview-rotate-left"))->isVisibleTo(&f.pane()));
    CHECK_FALSE(f.pane().button(QStringLiteral("preview-rotate-right"))->isVisibleTo(&f.pane()));
    CHECK_FALSE(f.pane().button(QStringLiteral("preview-save"))->isVisibleTo(&f.pane()));
}

TEST_CASE("a video plays in the preview: first frame, play, pause, seek and its information", "[ui][qt][preview][video]") {
    Fixture f;
    write_bytes(f.dir / "clip.avi", rgb_video());
    write(f.dir / "notes.txt", "text");
    f.start();
    f.on();
    f.select("clip.avi");
    REQUIRE(wait_for([&] { return f.pane().content() == PreviewPane::Content::Video; }));
    ui::VideoView* video = f.pane().video();
    CHECK(video->isVisible());
    // paused on its first frame, fitted like a picture
    REQUIRE(wait_for([&] { return shows_colour(f.pane(), 0xff0000); }));
    CHECK_FALSE(video->playing());
    CHECK(f.pane().image().size() == QSize(64, 48));
    CHECK(f.pane().button(QStringLiteral("preview-zoom-in"))->isEnabled());
    CHECK_FALSE(f.pane().button(QStringLiteral("preview-rotate-left"))->isVisibleTo(&f.pane()));  // turning is for pictures
    REQUIRE(wait_for([&] { return f.pane().info_summary().startsWith(QStringLiteral("64 × 48 · AVI · 0:03 · ")); }));
    bool has_duration = false;
    for (const auto& [label, value] : f.pane().info_rows()) {
        has_duration = has_duration || (label == QStringLiteral("Duration") && value == QStringLiteral("0:03"));
    }
    CHECK(has_duration);

    // play: the frames move on (green after a second)
    auto* play = video->findChild<QToolButton*>(QStringLiteral("preview-video-play"));
    REQUIRE(play != nullptr);
    QTest::mouseClick(play, Qt::LeftButton);
    REQUIRE(wait_for([&] { return video->playing(); }));
    CHECK(play->toolTip() == QStringLiteral("Pause"));
    REQUIRE(wait_for([&] { return shows_colour(f.pane(), 0x00ff00) && video->position() > 1000; }));
    QTest::mouseClick(play, Qt::LeftButton);
    REQUIRE(wait_for([&] { return !video->playing(); }));
    const auto time = video->findChild<QLabel*>(QStringLiteral("preview-video-time"));
    REQUIRE(time != nullptr);
    CHECK(time->text().endsWith(QStringLiteral(" / 0:03")));

    // a seek while paused shows that frame; a click on the picture plays
    video->seek(2500);
    REQUIRE(wait_for([&] { return shows_colour(f.pane(), 0x0000ff); }));
    QWidget* canvas = f.pane().findChild<QWidget*>(QStringLiteral("preview-canvas"));
    REQUIRE(canvas != nullptr);
    QTest::mouseClick(canvas, Qt::LeftButton, Qt::NoModifier, QPoint(5, 5));
    REQUIRE(wait_for([&] { return video->playing() || video->player()->mediaStatus() == QMediaPlayer::EndOfMedia; }));

    // another file stops it and hides the bar
    f.select("notes.txt");
    REQUIRE(wait_for([&] { return f.pane().content() == PreviewPane::Content::Text; }));
    CHECK_FALSE(video->is_open());
    CHECK_FALSE(video->playing());
    CHECK_FALSE(video->isVisible());
    CHECK(video->player()->source().isEmpty());
}

TEST_CASE("a file that isn't a playable video says so", "[ui][qt][preview][video]") {
    Fixture f;
    write(f.dir / "broken.mp4", std::string(4096, 'x'));
    f.start();
    f.on();
    f.select("broken.mp4");
    REQUIRE(wait_for([&] { return f.pane().message().contains(QStringLiteral("Cannot play this video")); }));
    CHECK(f.pane().message().startsWith(QStringLiteral("broken.mp4\n")));
    CHECK_FALSE(f.pane().video()->is_open());
    CHECK_FALSE(f.pane().video()->isVisible());
}

TEST_CASE("switching the preview off pauses its video", "[ui][qt][preview][video]") {
    Fixture f;
    write_bytes(f.dir / "clip.avi", rgb_video());
    f.start();
    f.on();
    f.select("clip.avi");
    REQUIRE(wait_for([&] { return f.pane().content() == PreviewPane::Content::Video && !f.pane().image().isNull(); }));
    f.pane().video()->play();
    REQUIRE(wait_for([&] { return f.pane().video()->playing(); }));
    f.preview().set_enabled(false);
    REQUIRE(wait_for([&] { return !f.pane().video()->playing(); }));
}

TEST_CASE("a paused video's frame is saved as a picture next to it, never over another file", "[ui][qt][preview][video]") {
    Fixture f;
    write_bytes(f.dir / "clip.avi", rgb_video());
    f.start();
    f.on();
    f.select("clip.avi");
    REQUIRE(wait_for([&] { return f.pane().content() == PreviewPane::Content::Video && shows_colour(f.pane(), 0xff0000); }));
    ui::VideoView* video = f.pane().video();
    auto* snapshot = video->findChild<QToolButton*>(QStringLiteral("preview-video-snapshot"));
    REQUIRE(snapshot != nullptr);
    CHECK(snapshot->isEnabled());  // paused on the first frame
    CHECK(snapshot->toolTip() == QStringLiteral("Save this frame as a picture"));

    // while it plays there is no frame to keep
    video->play();
    REQUIRE(wait_for([&] { return video->playing(); }));
    CHECK_FALSE(snapshot->isEnabled());
    video->pause();
    REQUIRE(wait_for([&] { return !video->playing(); }));

    // paused on the blue second: the frame is saved as "clip frame 0-02.png", pixel for pixel what shows
    video->seek(2500);
    REQUIRE(wait_for([&] { return shows_colour(f.pane(), 0x0000ff) && snapshot->isEnabled(); }));
    QTest::mouseClick(snapshot, Qt::LeftButton);
    const fs::path saved = f.dir / "clip frame 0-02.png";
    REQUIRE(wait_for([&] { return fs::exists(saved) && snapshot->isEnabled(); }));
    const QImage picture(QString::fromStdString(fileem::fs_util::to_utf8(saved)), "PNG");
    REQUIRE(!picture.isNull());
    CHECK(picture.size() == QSize(64, 48));
    CHECK(picture.convertToFormat(QImage::Format_RGB32) == f.pane().image().convertToFormat(QImage::Format_RGB32));
    CHECK(video->note() == QStringLiteral("Saved as clip frame 0-02.png"));

    // again at the same moment: a new name, the first picture untouched
    const auto first_size = fs::file_size(saved);
    QTest::mouseClick(snapshot, Qt::LeftButton);
    REQUIRE(wait_for([&] { return fs::exists(f.dir / "clip frame 0-02 (2).png") && snapshot->isEnabled(); }));
    CHECK(fs::file_size(saved) == first_size);
    CHECK(video->note() == QStringLiteral("Saved as clip frame 0-02 (2).png"));
    for (const auto& e : fs::directory_iterator(f.dir)) {
        CHECK(e.path().filename().string().rfind(".fileem-", 0) != 0);  // no temp file left
    }
    CHECK(video->is_open());  // still paused on the same frame
    CHECK_FALSE(video->playing());
}

TEST_CASE("a 3MF model shows in the 3D view: drag turns it, the wheel zooms, right-drag pans, double-click fits",
          "[ui][qt][preview][3d]") {
    const Headless3d headless(true);
    Fixture f;
    fixtures::ThreeMfSpec model;
    model.boxes = {{10, 20, 30, 0, 0, 0}, {10, 10, 10, 40, 0, 0}};
    write_bytes(f.dir / "blocks.3mf", fixtures::threemf(model));
    write_bytes(f.dir / "a.txt", fixtures::text("text"));
    f.start();
    f.on();

    f.select("blocks.3mf");
    REQUIRE(wait_for([&] { return f.pane().content() == PreviewPane::Content::Model3d; }));
    ui::ModelView* view = f.pane().model_view();
    REQUIRE(view != nullptr);
    CHECK(view->scene_triangles() == 24);  // both blocks (drawing them needs a graphics card: checked by hand)
    CHECK(f.pane().info_summary() == QStringLiteral("2 objects · 50.0 × 20.0 × 30.0 mm"));
    CHECK(f.pane().image().isNull());  // no picture drawn on the processor
    CHECK_FALSE(ui::ModelView::gpu_failed());
    CHECK(view->focusPolicy() == Qt::NoFocus);  // the keys keep driving the list

    const orbit::Camera start = view->camera();
    const QPoint mid(view->width() / 2, view->height() / 2);
    const auto mouse = [&](QEvent::Type type, QPoint at, Qt::MouseButton button, Qt::MouseButtons held,
                           Qt::KeyboardModifiers mods = Qt::NoModifier) {
        QMouseEvent e(type, QPointF(at), QPointF(view->mapToGlobal(at)), button, held, mods);
        QApplication::sendEvent(view, &e);
    };
    // a drag with the left button turns it
    mouse(QEvent::MouseButtonPress, mid, Qt::LeftButton, Qt::LeftButton);
    mouse(QEvent::MouseMove, mid + QPoint(60, 25), Qt::NoButton, Qt::LeftButton);
    mouse(QEvent::MouseButtonRelease, mid + QPoint(60, 25), Qt::LeftButton, Qt::NoButton);
    CHECK(view->camera().yaw != start.yaw);
    CHECK(view->camera().pitch > start.pitch);
    CHECK(view->camera().target == start.target);

    // the wheel zooms (no Ctrl needed: nothing scrolls here)
    QWheelEvent wheel(QPointF(mid), QPointF(view->mapToGlobal(mid)), QPoint(), QPoint(0, 120), Qt::NoButton,
                      Qt::NoModifier, Qt::NoScrollPhase, false);
    QApplication::sendEvent(view, &wheel);
    CHECK(view->camera().zoom == Catch::Approx(pv::ZOOM_STEP));

    // a right drag pans, and so does Shift + left drag; turning stays as it was
    const double yaw = view->camera().yaw;
    mouse(QEvent::MouseButtonPress, mid, Qt::RightButton, Qt::RightButton);
    mouse(QEvent::MouseMove, mid + QPoint(40, 0), Qt::NoButton, Qt::RightButton);
    mouse(QEvent::MouseButtonRelease, mid + QPoint(40, 0), Qt::RightButton, Qt::NoButton);
    const orbit::Vec3 panned = view->camera().target;
    CHECK(panned != start.target);
    mouse(QEvent::MouseButtonPress, mid, Qt::LeftButton, Qt::LeftButton, Qt::ShiftModifier);
    mouse(QEvent::MouseMove, mid + QPoint(0, 40), Qt::NoButton, Qt::LeftButton, Qt::ShiftModifier);
    mouse(QEvent::MouseButtonRelease, mid + QPoint(0, 40), Qt::LeftButton, Qt::NoButton, Qt::ShiftModifier);
    CHECK(view->camera().target != panned);
    CHECK(view->camera().yaw == yaw);

    // a double-click shows it whole again
    mouse(QEvent::MouseButtonDblClick, mid, Qt::LeftButton, Qt::LeftButton);
    CHECK(view->camera().zoom == 1);
    CHECK(view->camera().yaw == Catch::Approx(start.yaw));
    CHECK(view->camera().target == start.target);

    // the tool buttons: zoom, fit, turn; nothing to save, no 100%
    f.pane().button(QStringLiteral("preview-zoom-in"))->click();
    CHECK(view->camera().zoom == Catch::Approx(pv::ZOOM_STEP));
    f.pane().button(QStringLiteral("preview-zoom-out"))->click();
    CHECK(view->camera().zoom == Catch::Approx(1));
    CHECK_FALSE(f.pane().button(QStringLiteral("preview-save"))->isEnabled());
    CHECK_FALSE(f.pane().button(QStringLiteral("preview-actual"))->isEnabled());

    // the 3D controls (asked for 2026-12-02): a row of their own, the picture's rotate buttons hidden
    REQUIRE(f.pane().model_tools()->isVisibleTo(&f.pane()));
    CHECK_FALSE(f.pane().button(QStringLiteral("preview-rotate-right"))->isVisibleTo(&f.pane()));
    const double deg = std::acos(-1.0) / 180;
    f.pane().button(QStringLiteral("preview-3d-turn-right"))->click();
    CHECK(view->camera().yaw == Catch::Approx(start.yaw - 15 * deg));
    f.pane().button(QStringLiteral("preview-3d-turn-left"))->click();
    CHECK(view->camera().yaw == Catch::Approx(start.yaw));
    f.pane().button(QStringLiteral("preview-3d-tilt-down"))->click();
    CHECK(view->camera().pitch == Catch::Approx(start.pitch + 15 * deg));
    f.pane().button(QStringLiteral("preview-3d-tilt-up"))->click();
    CHECK(view->camera().pitch == Catch::Approx(start.pitch));
    for (const char* id : {"preview-3d-pan-left", "preview-3d-pan-right", "preview-3d-pan-up", "preview-3d-pan-down"}) {
        const orbit::Vec3 before = view->camera().target;
        f.pane().button(QString::fromLatin1(id))->click();
        CHECK(view->camera().target != before);
    }
    CHECK(view->camera().target[0] == Catch::Approx(start.target[0]).margin(1e-9));  // left and right cancel out
    // the standard views, from the cube's menu
    QToolButton* views = f.pane().button(QStringLiteral("preview-3d-views"));
    REQUIRE(views->menu() != nullptr);
    const auto pick = [&](const QString& label) {
        for (QAction* a : views->menu()->actions()) {
            if (a->text() == label) {
                a->trigger();
                return true;
            }
        }
        return false;
    };
    REQUIRE(pick(QStringLiteral("Top")));
    CHECK(view->camera().pitch == Catch::Approx(orbit::MAX_PITCH_DEGREES * deg));
    CHECK(view->camera().target == orbit::Vec3{0, 0, 0});
    REQUIRE(pick(QStringLiteral("Right")));
    CHECK(view->camera().yaw == Catch::Approx(std::acos(-1.0) / 2));
    CHECK(view->camera().pitch == Catch::Approx(0).margin(1e-12));
    REQUIRE(pick(QStringLiteral("3D (the starting view)")));
    CHECK(view->camera().yaw == Catch::Approx(start.yaw));
    CHECK(view->camera().pitch == Catch::Approx(start.pitch));
    f.pane().button(QStringLiteral("preview-3d-turn-right"))->click();
    f.pane().button(QStringLiteral("preview-fit"))->click();  // Fit is the starting view too
    CHECK(view->camera().yaw == Catch::Approx(start.yaw));

    // another file lets the model go (its buffers on the card too), and the 3D controls
    f.select("a.txt");
    REQUIRE(wait_for([&] { return f.pane().content() == PreviewPane::Content::Text; }));
    CHECK_FALSE(view->has_scene());
    CHECK_FALSE(f.pane().model_tools()->isVisibleTo(&f.pane()));
}

// The offscreen platform has no graphics card (QRhi is not supported there): the 3D view fails and the preview
// draws the model as a shaded picture instead, as on a computer without a usable driver.
TEST_CASE("a 3MF model previews as a shaded picture with its facts when the 3D view can't draw; else its own "
          "thumbnail; a damaged one says why",
          "[ui][qt][preview]") {
    const Headless3d headless(false);
    Fixture f;
    fixtures::ThreeMfSpec model;
    model.boxes = {{10, 20, 30, 0, 0, 0}, {10, 10, 10, 40, 0, 0}};
    model.title = "Two blocks";
    write_bytes(f.dir / "blocks.3mf", fixtures::threemf(model));
    fixtures::ThreeMfSpec only_thumb;
    only_thumb.model_override = "<model><resources/></model>";
    only_thumb.thumbnail = fixtures::png(64, 48, 200, 10, 10);
    write_bytes(f.dir / "thumb.3mf", fixtures::threemf(only_thumb));
    write_bytes(f.dir / "broken.3mf", fixtures::text("not a zip"));
    f.start();
    f.on();

    f.select("blocks.3mf");
    REQUIRE(wait_for([&] { return f.pane().content() == PreviewPane::Content::Image; }));
    CHECK(ui::ModelView::gpu_failed());
    const QImage& img = f.pane().image();
    CHECK(std::max(img.width(), img.height()) == pv::MODEL_SIDE);
    CHECK(qAlpha(img.pixel(0, 0)) == 0);  // a clear background
    // it says why it can't be turned
    CHECK(f.pane().info_summary() == QStringLiteral("2 objects · 50.0 × 20.0 × 30.0 mm · picture only (no 3D graphics)"));
    bool titled = false;
    for (const auto& [label, value] : f.pane().info_rows()) {
        titled = titled || (label == QStringLiteral("Title") && value == QStringLiteral("Two blocks"));
    }
    CHECK(titled);
    CHECK_FALSE(f.pane().button(QStringLiteral("preview-save"))->isEnabled());
    f.pane().button(QStringLiteral("preview-rotate-right"))->click();  // the view turns like a picture
    CHECK(f.pane().rotation() == 1);

    f.select("thumb.3mf");
    REQUIRE(wait_for([&] { return f.pane().content() == PreviewPane::Content::Image && f.pane().image().width() == 64; }));
    CHECK(f.pane().image().height() == 48);
    CHECK(f.pane().info_summary() == QStringLiteral("The file's own preview picture"));

    f.select("broken.3mf");
    REQUIRE(wait_for([&] { return f.pane().message().contains(QStringLiteral("not a readable ZIP package")); }));
}

// Needs a graphics card and a display, so it is hidden and run by hand:
//   FILEEM_TEST_QPA=xcb build/<preset>/tests/unit/fileem_unit_tests "[.gpu]"
// (FILEEM_GPU_SHOT=<file.png> keeps the frame). The shaders, the clip-space correction and the upload are only
// exercised here: the offscreen platform the other tests use has no graphics API.
TEST_CASE("the 3D view draws the model on a real graphics card", "[.gpu]") {
    testing::qt_app();
    fixtures::ThreeMfSpec spec;
    spec.boxes = {{20, 20, 20, 0, 0, 0}};
    const auto m = model3mf::read([parts = fixtures::threemf_parts(spec)](const std::string& name)
                                      -> std::optional<std::vector<std::uint8_t>> {
        for (const auto& [n, bytes] : parts) {
            if (n == name) {
                return bytes;
            }
        }
        return std::nullopt;
    });
    REQUIRE(m);
    ui::ModelView view;
    view.resize(400, 300);
    view.set_scene(std::make_shared<model3mf::Scene>(model3mf::bake(*m)));
    view.show();
    REQUIRE(wait_for([&] { return view.frames() > 0 || ui::ModelView::gpu_failed(); }));
    REQUIRE_FALSE(ui::ModelView::gpu_failed());
    const QImage shot = view.grab_frame();
    REQUIRE_FALSE(shot.isNull());
    if (const QString keep = qEnvironmentVariable("FILEEM_GPU_SHOT"); !keep.isEmpty()) {
        shot.save(keep);
    }
    CHECK(view.drawn_triangles() == 12);
    const QColor bg = view.palette().color(QPalette::Base);
    const QColor corner = shot.pixelColor(2, 2);
    const QColor middle = shot.pixelColor(shot.width() / 2, shot.height() / 2);
    CHECK(corner.rgb() == bg.rgb());
    CHECK(middle.rgb() != bg.rgb());  // the cube covers the middle
    CHECK(middle.blue() > middle.red());  // in the model's blue-grey
    // three faces in sight, in different light: more than one shade of the colour
    QSet<QRgb> shades;
    for (int y = 0; y < shot.height(); y += 4) {
        for (int x = 0; x < shot.width(); x += 4) {
            const QRgb px = shot.pixel(x, y);
            if (px != bg.rgb()) {
                shades.insert(px);
            }
        }
    }
    CHECK(shades.size() >= 3);
    // turned a quarter, it still covers the middle
    view.turn(90);
    const QImage turned = view.grab_frame();
    CHECK(turned.pixelColor(turned.width() / 2, turned.height() / 2).rgb() != bg.rgb());
}

// Also by hand (see above). The view draws in a native child window of its own: as a QRhiWidget, Qt destroyed and
// made again the whole window it was added to (the main window vanished and came back when a model was picked with
// the preview docked), and one constructed in a shown window got no QRhi at all.
TEST_CASE("the preview's 3D view draws in its own child window: the app's windows are never made again",
          "[.gpu]") {
    Fixture f;
    ui::ModelView::set_headless_for_tests(false);  // forgets earlier failures; the real graphics card
    fixtures::ThreeMfSpec model;
    model.boxes = {{10, 20, 30, 0, 0, 0}};
    write_bytes(f.dir / "block.3mf", fixtures::threemf(model));
    write_bytes(f.dir / "a.txt", fixtures::text("text"));
    f.start();
    f.on();
    f.preview().set_docked(true);
    f.wait_idle();
    SurfaceCounter main_window, preview_window;
    f.window->windowHandle()->installEventFilter(&main_window);
    if (QWindow* w = f.preview().windowHandle()) {
        w->installEventFilter(&preview_window);
    }

    f.select("block.3mf");
    REQUIRE(wait_for([&] {
        return f.pane().content() == PreviewPane::Content::Model3d && f.pane().model_view()->frames() > 0;
    }));
    ui::ModelView* view = f.pane().model_view();
    CHECK_FALSE(ui::ModelView::gpu_failed());
    CHECK(view->drawn_triangles() == 12);
    CHECK(main_window.destroyed == 0);

    // a drag on the child window turns the model; a click there leaves the keys with the list
    QWindow* surface = view->surface_window();
    REQUIRE(surface != nullptr);
    QWidget* focused = QApplication::focusWidget();
    const double yaw = view->camera().yaw;
    const QPoint mid(surface->width() / 2, surface->height() / 2);
    QTest::mousePress(surface, Qt::LeftButton, {}, mid);
    QMouseEvent move(QEvent::MouseMove, QPointF(mid + QPoint(50, 0)), QPointF(surface->mapToGlobal(mid + QPoint(50, 0))),
                     Qt::NoButton, Qt::LeftButton, Qt::NoModifier);
    QCoreApplication::sendEvent(surface, &move);
    QTest::mouseRelease(surface, Qt::LeftButton, {}, mid + QPoint(50, 0));
    CHECK(view->camera().yaw != yaw);
    QCoreApplication::processEvents();
    CHECK(QApplication::focusWidget() == focused);

    // floating and docked again: drawn each time, and still no window made again
    for (const bool dock : {false, true}) {
        INFO("docked " << dock);
        const int before = view->frames();
        f.preview().set_docked(dock);
        view->turn(20);
        CHECK(wait_for([&] { return view->frames() > before || ui::ModelView::gpu_failed(); }));
        CHECK_FALSE(ui::ModelView::gpu_failed());
        CHECK(f.pane().content() == PreviewPane::Content::Model3d);
    }
    // and away to a text file and back
    f.select("a.txt");
    REQUIRE(wait_for([&] { return f.pane().content() == PreviewPane::Content::Text; }));
    f.select("block.3mf");
    const int before = view->frames();
    REQUIRE(wait_for([&] { return f.pane().content() == PreviewPane::Content::Model3d && view->frames() > before; }));
    CHECK(main_window.destroyed == 0);
    CHECK(preview_window.destroyed == 0);
}

TEST_CASE("STL and OBJ models show in the 3D view", "[ui][qt][preview][3d]") {
    const Headless3d headless(true);
    Fixture f;
    write(f.dir / "one.stl", "solid a\nfacet normal 0 0 1\nouter loop\nvertex 0 0 0\nvertex 4 0 0\nvertex 0 5 0\n"
                             "endloop\nendfacet\nendsolid a\n");
    write(f.dir / "two.obj", "v 0 0 0\nv 1 0 0\nv 1 1 0\nv 0 1 0\nf 1 2 3 4\n");
    write(f.dir / "bad.stl", "solid a\nendsolid a\n");
    f.start();
    f.on();
    f.select("one.stl");
    REQUIRE(wait_for([&] { return f.pane().content() == PreviewPane::Content::Model3d; }));
    CHECK(f.pane().model_view()->scene_triangles() == 1);
    f.select("two.obj");
    REQUIRE(wait_for([&] {
        return f.pane().content() == PreviewPane::Content::Model3d && f.pane().model_view()->scene_triangles() == 2;
    }));
    f.select("bad.stl");
    REQUIRE(f.settled());
    CHECK(f.pane().content() == PreviewPane::Content::Message);
    CHECK(button(f.pane(), "preview-as-text")->isVisible());
}
