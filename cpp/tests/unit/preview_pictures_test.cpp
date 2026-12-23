// The preview's SVG drawings, moving pictures and folders, inside a real main window (preview_fixture.h).
#include <QTest>
#include <QToolButton>
#include <catch2/catch_test_macros.hpp>
#include <set>

#include "../fixtures/fixtures_qt.h"
#include "preview_fixture.h"
#include "ui/moving_picture.h"

using namespace fileem;
using ui::PreviewPane;
using namespace fileem::preview_tests;

TEST_CASE("an SVG shows as a picture, and as text when asked for", "[ui][qt][preview][svg]") {
    Fixture f;
    const std::string drawing = "<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"20\" height=\"10\">"
                                "<rect width=\"20\" height=\"10\" fill=\"#ff0000\"/></svg>";
    write(f.dir / "a.svg", drawing);
    write(f.dir / "b.svg", "<svg broken");
    f.start();
    f.on();
    f.select("a.svg");
    REQUIRE(wait_for([&] { return f.pane().content() == PreviewPane::Content::Image; }));
    CHECK(f.pane().image().width() > 500);  // sharp, not 20 pixels blown up
    CHECK(f.pane().info_summary().startsWith(QStringLiteral("20 × 10")));
    CHECK(f.pane().button(QStringLiteral("preview-show-as"))->isVisible());
    f.pane().view_as_chosen(preview::ViewAs::Xml);
    REQUIRE(wait_for([&] { return f.pane().content() == PreviewPane::Content::Text; }));
    CHECK(f.pane().text().toStdString() == drawing);
    CHECK(f.pane().check_kind() == text_check::Kind::Xml);
    f.pane().view_as_chosen(preview::ViewAs::Auto);
    REQUIRE(wait_for([&] { return f.pane().content() == PreviewPane::Content::Image; }));
    // one that can't be drawn shows its text
    f.select("b.svg");
    REQUIRE(wait_for([&] { return f.pane().content() == PreviewPane::Content::Text; }));
    CHECK(f.pane().text() == QStringLiteral("<svg broken"));
}

TEST_CASE("a moving GIF moves, turned too, and can be paused", "[ui][qt][preview][animation]") {
    Fixture f;
    write_bytes(f.dir / "a.gif", fixtures::gif(40, 20, {0xff0000, 0x00ff00, 0x0000ff}, 4));
    write_bytes(f.dir / "b.gif", fixtures::gif(40, 20, {0xff0000}, 4));
    f.start();
    f.on();
    f.select("a.gif");
    REQUIRE(wait_for([&] { return f.pane().content() == PreviewPane::Content::Image; }));
    PreviewPane& pane = f.pane();
    QToolButton* button = pane.button(QStringLiteral("preview-moving"));
    REQUIRE(button != nullptr);
    CHECK(button->isVisible());
    CHECK(button->toolTip() == QStringLiteral("Pause"));
    const auto colour = [&] { return pane.image().pixel(5, 5) & 0xffffff; };
    std::set<unsigned> seen;
    REQUIRE(wait_for([&] {
        seen.insert(colour());
        return seen.size() == 3;
    }));
    pane.rotate(1);
    CHECK(pane.image().size() == QSize(20, 40));
    seen.clear();
    REQUIRE(wait_for([&] {
        seen.insert(colour());
        return seen.size() == 3;
    }));
    CHECK(pane.image().size() == QSize(20, 40));
    QTest::mouseClick(button, Qt::LeftButton);
    CHECK(pane.moving()->paused());
    CHECK(button->toolTip() == QStringLiteral("Play"));
    const auto held = colour();
    QTest::qWait(200);
    CHECK(colour() == held);
    QTest::mouseClick(button, Qt::LeftButton);
    CHECK(wait_for([&] { return colour() != held; }));
    // one that doesn't move has no button, and stops the last one
    f.select("b.gif");
    REQUIRE(wait_for([&] { return f.settled() && pane.title() == QStringLiteral("b.gif"); }));
    REQUIRE(wait_for([&] { return pane.content() == PreviewPane::Content::Image; }));
    CHECK_FALSE(button->isVisible());
    CHECK_FALSE(pane.moving()->active());
}

TEST_CASE("a folder's preview counts what is in it and names the largest files", "[ui][qt][preview][folder-summary]") {
    Fixture f;
    write(f.dir / "sub" / "small.txt", "x");
    write(f.dir / "sub" / "deep" / "big.bin", std::string(4096, 'x'));
    f.start();
    f.on();
    f.select("sub");
    REQUIRE(wait_for([&] { return f.pane().message().contains(QStringLiteral("Largest files")); }));
    CHECK(f.pane().message().startsWith(QStringLiteral("sub\nFolder\n\n1 folder and 1 file\n"
                                                       "With everything in its folders: 2 files · 4.00 KB")));
    CHECK(f.pane().message().contains(QStringLiteral("deep/big.bin")));
}
