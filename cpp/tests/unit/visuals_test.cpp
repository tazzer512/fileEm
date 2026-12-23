// The music visualiser's pictures: every visual draws, in three colour schemes that differ, and moves with the music.
#include <QImage>
#include <QPainter>
#include <QTest>
#include <QTransform>
#include <catch2/catch_test_macros.hpp>
#include <algorithm>
#include <array>
#include <cmath>
#include <utility>
#include <vector>

#include "qt_app.h"
#include "ui/dancer.h"
#include "ui/demo_scene.h"
#include "ui/spectrum_view.h"
#include "ui/visuals.h"
#include "ui/wireframes.h"
using namespace fileem;
using ui::Visual;

namespace {

constexpr std::array kShown{Visual::Bars, Visual::Waves, Visual::Levels, Visual::Demo};

/// Stereo: 200 Hz on the left, 1500 Hz on the right.
std::vector<float> two_tones(std::size_t frames) {
    std::vector<float> out;
    for (std::size_t i = 0; i < frames; ++i) {
        const double t = static_cast<double>(i) / 48000;
        out.push_back(static_cast<float>(0.8 * std::sin(6.283185307179586 * 200 * t)));
        out.push_back(static_cast<float>(0.8 * std::sin(6.283185307179586 * 1500 * t)));
    }
    return out;
}

QImage picture(ui::SpectrumView& view) {
    return view.grab().toImage().convertToFormat(QImage::Format_RGB32);
}

}  // namespace

TEST_CASE("every visual draws the music, in three colour schemes a click goes through", "[ui][qt][preview][audio]") {
    testing::qt_app();
    ui::SpectrumView view;
    view.resize(400, 200);
    view.show();
    REQUIRE(QTest::qWaitForWindowExposed(&view));
    int chosen = 0;
    QObject::connect(&view, &ui::SpectrumView::colours_changed, &view, [&] { ++chosen; });
    for (const Visual v : kShown) {
        INFO(ui::visual_id(v).toStdString());
        CHECK(ui::visual_of(ui::visual_id(v)) == v);
        view.clear();
        view.set_visual(v);
        const QImage still = picture(view);
        view.push(two_tones(8192), 2, 48000);
        view.step_for_tests(0.05);
        CHECK(picture(view) != still);
        std::vector<QImage> schemes;
        for (int i = 0; i < ui::visuals::COLOURS; ++i) {
            CHECK(view.colours(v) == i);
            schemes.push_back(picture(view));
            QTest::mouseClick(&view, Qt::LeftButton);
        }
        CHECK(view.colours(v) == 0);  // round again
        CHECK(schemes[0] != schemes[1]);
        CHECK(schemes[1] != schemes[2]);
        CHECK(schemes[0] != schemes[2]);
        CHECK(picture(view) == schemes[0]);
    }
    CHECK(chosen == 4 * ui::visuals::COLOURS);
    CHECK(ui::visual_of(QStringLiteral("nonsense")) == Visual::Bars);
}

TEST_CASE("the waves are the speakers' own, or the channels given", "[ui][qt][preview][audio]") {
    testing::qt_app();
    ui::SpectrumView view;
    view.resize(300, 150);
    view.show();
    REQUIRE(QTest::qWaitForWindowExposed(&view));
    view.set_visual(Visual::Waves);
    view.push(two_tones(48000), 2, 48000);
    const auto waves = view.waves();
    REQUIRE(waves.size() == 2);
    CHECK(waves[0].name == QStringLiteral("Left"));
    CHECK(waves[0].samples.size() == 1024);  // never more than what shows
    const auto crossings = [](const std::vector<float>& s) {
        int n = 0;
        for (std::size_t i = 1; i < s.size(); ++i) {
            n += (s[i - 1] < 0) != (s[i] < 0) ? 1 : 0;
        }
        return n;
    };
    CHECK(crossings(waves[1].samples) > 4 * crossings(waves[0].samples));  // each its own tone
    view.set_waves({{QStringLiteral("Voice 1"), {0.0F, 1.0F}}, {QStringLiteral("Voice 2"), {}}, {QStringLiteral("Voice 3"), {}}});
    CHECK(view.waves().size() == 3);
    static_cast<void>(picture(view));  // channels without samples draw as empty lanes
    view.silence();
    CHECK(view.waves().empty());
}

TEST_CASE("the coloured levels go from green over yellow and orange to red at the top", "[ui][qt][preview][audio]") {
    const auto hue = [](double height) { return ui::visuals::level_colour(height, 0).hsvHue(); };
    CHECK(hue(1.0) < 6);
    CHECK((hue(0.82) > 20 && hue(0.82) < 40));   // orange
    CHECK((hue(0.65) > 45 && hue(0.65) < 65));   // yellow
    CHECK((hue(0.0) > 120 && hue(0.0) < 160));   // green
}

TEST_CASE("a loud bar runs from green over yellow to red, a soft one stays green", "[ui][qt][preview][audio]") {
    testing::qt_app();
    ui::SpectrumView view;
    view.resize(400, 200);
    view.show();
    REQUIRE(QTest::qWaitForWindowExposed(&view));
    view.set_visual(Visual::Bars);
    for (int i = 0; i < 20; ++i) {
        view.push(two_tones(1600), 2, 48000);
        view.step_for_tests(1 / 30.0);
    }
    const QImage image = picture(view);
    // strong colours only: not the empty bars, the background or the white peaks
    int greens = 0;
    int reds_low = 0;
    int warm_high = 0;
    for (int y = 0; y < image.height(); ++y) {
        for (int x = 0; x < image.width(); ++x) {
            const QColor c = image.pixelColor(x, y);
            if (c.hsvSaturation() < 170 || c.value() < 130) {
                continue;
            }
            const bool low = y > image.height() * 3 / 4;
            const bool green = c.hsvHue() > 85 && c.hsvHue() < 160;
            greens += low && green ? 1 : 0;
            reds_low += low && c.hsvHue() < 60 ? 1 : 0;
            warm_high += y < image.height() / 2 && c.hsvHue() < 75 ? 1 : 0;
        }
    }
    CHECK(greens > 20);
    CHECK(reds_low == 0);
    CHECK(warm_high > 20);
}

TEST_CASE("the dancer's figure keeps its feet on the floor, moves, and comes round", "[ui][qt][preview][audio]") {
    const auto bounds = [](double dance) {
        QRectF all;
        for (const QPolygonF& shape : ui::dancer::figure(dance)) {
            all |= shape.boundingRect();
        }
        return all;
    };
    for (int i = 0; i < 160; ++i) {  // all sixteen beats
        const double at = i / 10.0;
        const QRectF now = bounds(at);
        INFO("beat " << at);
        CHECK(std::abs(now.bottom()) < 0.02);  // one foot stands at least
        CHECK((now.height() > 0.8 && now.height() < 1.2));
        CHECK((now.left() > -0.6 && now.right() < 0.6));
        CHECK(ui::dancer::figure(at) != ui::dancer::figure(at + 0.5));
        const QRectF next = bounds(at + 0.02);  // never a jump
        CHECK(std::abs(next.top() - now.top()) < 0.04);
        CHECK(std::abs(next.left() - now.left()) < 0.06);
        CHECK(std::abs(next.right() - now.right()) < 0.06);
    }
    CHECK(bounds(-1.5) == bounds(14.5));  // an after-image from before the start
}

TEST_CASE("the demo goes through all its shots, each a picture of its own", "[ui][qt][preview][audio]") {
    testing::qt_app();
    ui::DemoScene scene(7);
    const std::vector<float> none(32, 0.0F);
    std::vector<QImage> seen;
    for (int i = 0; i < 3000 && static_cast<int>(seen.size()) < ui::DemoScene::SHOTS; ++i) {
        scene.step(1 / 30.0, none);
        const int middle = static_cast<int>(seen.size()) * ui::DemoScene::SHOT_BEATS + ui::DemoScene::SHOT_BEATS / 2;
        if (scene.dance() < middle) {
            continue;
        }
        CHECK(scene.shot() == static_cast<int>(seen.size()));
        QImage image(480, 270, QImage::Format_RGB32);
        QPainter p(&image);
        scene.paint(p, image.rect(), QStringLiteral("A title"), 0);
        for (const QImage& other : seen) {
            CHECK(image.pixelColor(5, 5) != other.pixelColor(5, 5));  // another backdrop
        }
        seen.push_back(image);
    }
    CHECK(seen.size() == static_cast<std::size_t>(ui::DemoScene::SHOTS));
}

TEST_CASE("the dancer is a body with curves, not a doll of sticks", "[ui][qt][preview][audio]") {
    testing::qt_app();
    for (int beat = 0; beat < 16; ++beat) {
        INFO("beat " << beat);
        for (const QPolygonF& shape : ui::dancer::figure(beat)) {
            for (qsizetype i = 1; i < shape.size(); ++i) {  // round outlines: no long straight edges
                const QPointF edge = shape[i] - shape[i - 1];
                CHECK(std::hypot(edge.x(), edge.y()) < 0.05);
            }
        }
    }
    // hands on the hips, facing us: the body alone is narrower at the waist than above and below it
    const QPolygonF body = ui::dancer::figure(14).front();
    const auto width_at = [&](double part) {
        const QRectF all = body.boundingRect();
        QImage image(400, 400, QImage::Format_RGB32);
        image.fill(Qt::white);
        QPainter p(&image);
        p.setBrush(Qt::black);
        p.setPen(Qt::NoPen);
        p.drawPolygon(QTransform::fromTranslate(-all.left(), -all.top()).map(body) * QTransform::fromScale(1000, 1000));
        p.end();
        int dark = 0;
        for (int x = 0; x < image.width(); ++x) {
            dark += image.pixelColor(x, static_cast<int>(all.height() * 1000 * part)).value() < 128 ? 1 : 0;
        }
        return dark;
    };
    CHECK(width_at(0.55) > 60);
    CHECK(width_at(0.55) < width_at(0.2) * 0.85);
    CHECK(width_at(0.55) < width_at(0.85) * 0.85);
}

TEST_CASE("the wireframes are whole solids", "[ui][preview][audio]") {
    using Kind = ui::Wireframes::Kind;
    const auto corners_and_lines = [](Kind kind) {
        const auto& m = ui::Wireframes::mesh(kind);
        return std::pair(m.points.size(), m.lines.size());
    };
    CHECK(corners_and_lines(Kind::Tetrahedron) == std::pair<std::size_t, std::size_t>(4, 6));
    CHECK(corners_and_lines(Kind::Cube) == std::pair<std::size_t, std::size_t>(8, 12));
    CHECK(corners_and_lines(Kind::Octahedron) == std::pair<std::size_t, std::size_t>(6, 12));
    CHECK(corners_and_lines(Kind::Icosahedron) == std::pair<std::size_t, std::size_t>(12, 30));
    CHECK(corners_and_lines(Kind::Dodecahedron) == std::pair<std::size_t, std::size_t>(20, 30));
    for (int k = 0; k < ui::Wireframes::KINDS; ++k) {
        const auto& m = ui::Wireframes::mesh(static_cast<Kind>(k));
        for (const auto& c : m.points) {
            CHECK(std::hypot(c[0], c[1], c[2]) < 1.0001);
        }
        for (const auto& [from, to] : m.lines) {
            CHECK((from != to && from >= 0 && to >= 0));
            CHECK(std::max(from, to) < static_cast<int>(m.points.size()));
        }
    }
}

TEST_CASE("the wireframes fly about by lot and stay in the picture", "[ui][qt][preview][audio]") {
    testing::qt_app();
    const std::array<QColor, 3> colours{Qt::red, Qt::green, Qt::blue};
    const auto picture_of = [&](const ui::Wireframes& w) {
        QImage image(320, 240, QImage::Format_RGB32);
        image.fill(Qt::black);
        QPainter p(&image);
        w.paint(p, QSizeF(320, 240), 0, colours);
        return image;
    };
    QImage black(320, 240, QImage::Format_RGB32);
    black.fill(Qt::black);
    ui::Wireframes one(1);
    CHECK(picture_of(one) == picture_of(ui::Wireframes(1)));
    CHECK(picture_of(one) != picture_of(ui::Wireframes(2)));
    for (int round = 0; round < 50; ++round) {
        const QImage before = picture_of(one);
        CHECK(before != black);
        const int count = static_cast<int>(one.solids().size());
        CHECK((count >= ui::Wireframes::FEWEST && count <= ui::Wireframes::MOST));
        for (std::size_t i = 1; i < one.solids().size(); ++i) {
            CHECK(one.solids()[i].kind != one.solids()[i - 1].kind);
        }
        for (int i = 0; i < 100; ++i) {
            one.step(0.1, 0.5);
            for (const auto& s : one.solids()) {
                CHECK((std::abs(s.at[0]) <= 1 && std::abs(s.at[1]) <= 1 && s.at[2] >= 0 && s.at[2] <= 1));
            }
            if (i % 10 == 0) {
                one.kick();
            }
        }
        CHECK(picture_of(one) != before);
        one.deal();
    }
}

TEST_CASE("every shot of the demo has wireframes of its own", "[ui][qt][preview][audio]") {
    ui::DemoScene scene(3);
    const std::vector<float> none(32, 0.0F);
    const auto looks = [&] {  // what a solid keeps while it flies
        std::vector<double> out;
        for (const auto& s : scene.wireframes().solids()) {
            out.push_back(s.radius);
        }
        return out;
    };
    int changes = 0;
    for (int i = 0; i < 1500; ++i) {
        const int shot = scene.shot();
        const std::vector<double> before = looks();
        scene.step(1 / 30.0, none);
        CHECK((looks() != before) == (scene.shot() != shot));
        changes += scene.shot() != shot ? 1 : 0;
    }
    CHECK(changes >= 5);
}

TEST_CASE("the demo's dancer steps on the beat, and stands still without music", "[ui][qt][preview][audio]") {
    testing::qt_app();
    ui::DemoScene scene;
    const std::vector<float> quiet(32, 0.1F);
    const std::vector<float> loud(32, 0.9F);
    const auto shot = [&] {
        QImage image(480, 270, QImage::Format_RGB32);
        QPainter p(&image);
        scene.paint(p, image.rect(), QStringLiteral("A title"), 0);
        return image;
    };
    const QImage first = shot();
    CHECK(shot() == first);  // painting moves nothing
    int beats = 0;
    for (int i = 0; i < 120; ++i) {  // 4 seconds, a beat every half of one
        scene.step(1 / 30.0, i % 15 < 3 ? loud : quiet);
        beats += scene.beat() == 1 ? 1 : 0;
    }
    CHECK(beats >= 7);  // the first may be too soon to be one
    CHECK(beats <= 8);
    CHECK(scene.dance() > 6);
    CHECK(scene.dance() < 10);
    CHECK(shot() != first);
    for (const QSize size : {QSize(17, 17), QSize(2000, 40), QSize(40, 2000)}) {  // odd panes
        QImage image(size, QImage::Format_RGB32);
        QPainter p(&image);
        scene.paint(p, image.rect(), QString(), 2);
    }
}

// By hand, to look at them: FILEEM_PICTURES=<folder> fileem_unit_tests "[.pictures]"
TEST_CASE("the visuals as pictures", "[.pictures]") {
    testing::qt_app();
    const QString folder = qEnvironmentVariable("FILEEM_PICTURES");
    REQUIRE_FALSE(folder.isEmpty());
    ui::SpectrumView view;
    view.resize(640, 360);
    view.set_title(QStringLiteral("Comic Bakery"));
    view.show();
    REQUIRE(QTest::qWaitForWindowExposed(&view));
    for (const Visual v : kShown) {
        view.set_visual(v);
        for (int i = 0; i < ui::visuals::COLOURS; ++i) {
            for (int step = 0; step < 24; ++step) {
                view.push(two_tones(1600), 2, 48000);
                view.step_for_tests(1 / 30.0);
            }
            REQUIRE(view.grab().save(QStringLiteral("%1/%2-%3.png").arg(folder, ui::visual_id(v)).arg(i)));
            QTest::mouseClick(&view, Qt::LeftButton);
        }
    }
}
