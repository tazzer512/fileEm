// The preview's music, tracker modules and SID tunes, inside a real main window (preview_fixture.h).
#include <QAudioDevice>
#include <QElapsedTimer>
#include <QLabel>
#include <QMediaDevices>
#include <QMediaPlayer>
#include <QSlider>
#include <QTest>
#include <QToolButton>
#include <catch2/catch_test_macros.hpp>
#include <cmath>
#include <cstdio>
#include <iterator>

#include "core/preview_lines.h"
#include "core/preview_text.h"
#include "core/session.h"
#include "img/sid.h"
#include "img/tracker.h"
#include "preview_fixture.h"
#include "ui/audio_view.h"
#include "ui/dialogs.h"
#include "ui/module_player.h"
#include "ui/spectrum_view.h"
#include "ui/video_view.h"

#include <unistd.h>

using namespace fileem;
using fileem::testing::TempDir;
using ui::PreviewPane;
using namespace fileem::preview_tests;
namespace fs = std::filesystem;

TEST_CASE("a music file plays in the preview: its tags, the visualiser and its information", "[ui][qt][preview][audio]") {
    Fixture f;
    write_bytes(f.dir / "tone.wav", tagged_tone());
    write(f.dir / "notes.txt", "text");
    f.start();
    f.on();
    f.select("tone.wav");
    REQUIRE(wait_for([&] { return f.pane().content() == PreviewPane::Content::Audio; }));
    ui::AudioView* audio = f.pane().audio();
    CHECK(audio->isVisible());
    CHECK_FALSE(f.pane().video()->isVisible());
    // opened paused; the tags head it
    REQUIRE(wait_for([&] { return audio->heading() == QStringLiteral("Test Tone"); }));
    CHECK(audio->subheading() == QStringLiteral("Fixture Band · Signals · 1987"));
    CHECK_FALSE(audio->playing());
    CHECK_FALSE(f.pane().button(QStringLiteral("preview-zoom-in"))->isEnabled());  // nothing to zoom
    CHECK_FALSE(f.pane().button(QStringLiteral("preview-actual"))->isEnabled());
    REQUIRE(wait_for([&] { return f.pane().info_summary().startsWith(QStringLiteral("WAV · 0:03 · ")); }));
    CHECK(info_value(f.pane(), QStringLiteral("Title")) == QStringLiteral("Test Tone"));
    CHECK(info_value(f.pane(), QStringLiteral("Artist")) == QStringLiteral("Fixture Band"));
    CHECK(info_value(f.pane(), QStringLiteral("Duration")) == QStringLiteral("0:03"));

    // the visualiser is on by default, still while nothing plays
    ui::SpectrumView* bars = audio->spectrum();
    CHECK(audio->visualiser());
    CHECK(bars->isVisible());
    CHECK_FALSE(bars->animating());

    // play: the 1 kHz band rises, and the samples tell the rate and channels
    auto* play = audio->findChild<QToolButton*>(QStringLiteral("preview-audio-play"));
    REQUIRE(play != nullptr);
    QTest::mouseClick(play, Qt::LeftButton);
    REQUIRE(wait_for([&] { return audio->playing(); }));
    CHECK(play->toolTip() == QStringLiteral("Pause"));
    const auto& analyzer = bars->analyzer();
    const auto loudest = [&] {
        const auto& l = analyzer.levels();
        return static_cast<int>(std::max_element(l.begin(), l.end()) - l.begin());
    };
    REQUIRE(wait_for([&] { return bars->animating() && analyzer.rate() == 44100 && analyzer.levels()[static_cast<std::size_t>(loudest())] > 0.8f; }));
    const auto [low, high] = analyzer.band_range(loudest());
    CHECK(low <= 1000);
    CHECK(high > 1000);
    REQUIRE(wait_for([&] { return info_value(f.pane(), QStringLiteral("Sample rate")) == QStringLiteral("44.1 kHz"); }));
    CHECK(info_value(f.pane(), QStringLiteral("Channels")) == QStringLiteral("Stereo"));

    // the button turns the visualiser off: hidden, nothing analysed or drawn
    auto* toggle = audio->findChild<QToolButton*>(QStringLiteral("preview-audio-visualiser"));
    REQUIRE(toggle != nullptr);
    CHECK(toggle->isChecked());
    CHECK(toggle->toolTip() == QStringLiteral("Visualiser: Bars. Click for: Waves per channel"));
    for (const ui::Visual v : {ui::Visual::Waves, ui::Visual::Levels, ui::Visual::Demo, ui::Visual::Off}) {
        CHECK(audio->visualiser());
        QTest::mouseClick(toggle, Qt::LeftButton);
        CHECK(audio->visual() == v);
        CHECK(bars->visual() == v);
    }
    CHECK_FALSE(audio->visualiser());
    CHECK_FALSE(toggle->isChecked());
    CHECK(toggle->toolTip() == QStringLiteral("Visualiser: Off. Click for: Bars"));
    CHECK_FALSE(bars->isVisible());
    CHECK_FALSE(bars->animating());
    QTest::qWait(150);
    CHECK_FALSE(bars->animating());  // the music plays on, the bars stay still
    CHECK(audio->playing());
    CHECK(analyzer.settled());
    // and on again while it plays
    QTest::mouseClick(toggle, Qt::LeftButton);
    CHECK(bars->isVisible());
    REQUIRE(wait_for([&] { return bars->animating() && !analyzer.settled(); }));

    // paused: the bars fall back and the animation stops
    QTest::mouseClick(play, Qt::LeftButton);
    REQUIRE(wait_for([&] { return !audio->playing(); }));
    REQUIRE(wait_for([&] { return !bars->animating(); }, 5000));
    CHECK(analyzer.settled());
    const auto time = audio->findChild<QLabel*>(QStringLiteral("preview-audio-time"));
    REQUIRE(time != nullptr);
    CHECK(time->text().endsWith(QStringLiteral(" / 0:03")));

    // another file stops it
    f.select("notes.txt");
    REQUIRE(wait_for([&] { return f.pane().content() == PreviewPane::Content::Text; }));
    CHECK_FALSE(audio->is_open());
    CHECK_FALSE(audio->playing());
    CHECK_FALSE(audio->isVisible());
    CHECK(audio->player()->source().isEmpty());
}

TEST_CASE("a music file without tags is headed by its name", "[ui][qt][preview][audio]") {
    Fixture f;
    write_bytes(f.dir / "plain.wav", fixtures::wav(22050, 1, 1.0, 440));
    f.start();
    f.on();
    f.select("plain.wav");
    REQUIRE(wait_for([&] { return f.pane().content() == PreviewPane::Content::Audio; }));
    REQUIRE(wait_for([&] { return f.pane().info_summary().startsWith(QStringLiteral("WAV · 0:01")); }));
    CHECK(f.pane().audio()->heading() == QStringLiteral("plain.wav"));
    CHECK(f.pane().audio()->subheading().isEmpty());
    CHECK(f.pane().audio()->cover().isNull());
    f.pane().audio()->play();
    REQUIRE(wait_for([&] { return info_value(f.pane(), QStringLiteral("Channels")) == QStringLiteral("Mono"); }));
    CHECK(info_value(f.pane(), QStringLiteral("Sample rate")) == QStringLiteral("22.1 kHz"));
}

TEST_CASE("the visualiser's choice holds for the next file and the next start", "[ui][qt][preview][audio]") {
    Fixture f;
    write_bytes(f.dir / "a.wav", fixtures::wav(8000, 1, 1.0, 440));
    write_bytes(f.dir / "b.wav", fixtures::wav(8000, 1, 1.0, 880));
    f.start();
    f.on();
    f.select("a.wav");
    REQUIRE(wait_for([&] { return f.pane().content() == PreviewPane::Content::Audio; }));
    auto* toggle = f.pane().audio()->findChild<QToolButton*>(QStringLiteral("preview-audio-visualiser"));
    REQUIRE(toggle != nullptr);
    // the second colours of the waves: a click in them
    ui::SpectrumView* view = f.pane().audio()->spectrum();
    QTest::mouseClick(toggle, Qt::LeftButton);
    QTest::mouseClick(view, Qt::LeftButton);
    CHECK(view->colours(ui::Visual::Waves) == 1);
    CHECK(view->colours(ui::Visual::Bars) == 0);
    for (int i = 0; i < 3; ++i) {
        QTest::mouseClick(toggle, Qt::LeftButton);
    }
    CHECK_FALSE(f.pane().audio()->visualiser());
    f.select("b.wav");
    REQUIRE(wait_for([&] { return f.pane().content() == PreviewPane::Content::Audio && f.pane().audio()->is_open() &&
                                  f.pane().audio()->heading() == QStringLiteral("b.wav"); }));
    CHECK_FALSE(f.pane().audio()->visualiser());
    CHECK_FALSE(f.pane().audio()->spectrum()->isVisible());
    f.window.reset();
    CHECK(Session::load(f.session_file)->get("preview.visual") == "off");
    f.start();
    REQUIRE(wait_for([&] { return f.preview().enabled(); }));
    CHECK_FALSE(f.pane().audio()->visualiser());
    CHECK(f.pane().audio()->spectrum()->colours(ui::Visual::Waves) == 1);
    // and on again: saved as on
    f.pane().audio()->findChild<QToolButton*>(QStringLiteral("preview-audio-visualiser"))->click();
    CHECK(f.pane().audio()->visualiser());
    f.window.reset();
    CHECK(Session::load(f.session_file)->get("preview.visual") == "bars");
    // a session from when it was only on or off
    {
        auto s = Session::load(f.session_file);
        s->remove_prefix("preview.visual");
        s->put_bool("preview.visualiser", false);
        s->save();
    }
    f.start();
    CHECK(f.pane().audio()->visual() == ui::Visual::Off);
}

TEST_CASE("a file that isn't playable music says so", "[ui][qt][preview][audio]") {
    Fixture f;
    write(f.dir / "broken.mp3", std::string(4096, 'x'));
    f.start();
    f.on();
    f.select("broken.mp3");
    REQUIRE(wait_for([&] { return f.pane().message().contains(QStringLiteral("Cannot play this file")); }));
    CHECK(f.pane().message().startsWith(QStringLiteral("broken.mp3\n")));
    CHECK_FALSE(f.pane().audio()->is_open());
    CHECK_FALSE(f.pane().audio()->isVisible());
}

TEST_CASE("switching the preview off pauses its music", "[ui][qt][preview][audio]") {
    Fixture f;
    write_bytes(f.dir / "tone.wav", fixtures::wav(8000, 1, 5.0, 440));
    f.start();
    f.on();
    f.select("tone.wav");
    REQUIRE(wait_for([&] { return f.pane().content() == PreviewPane::Content::Audio; }));
    f.pane().audio()->play();
    REQUIRE(wait_for([&] { return f.pane().audio()->playing(); }));
    f.preview().set_enabled(false);
    REQUIRE(wait_for([&] { return !f.pane().audio()->playing(); }));
    CHECK_FALSE(f.pane().audio()->spectrum()->animating());
}

TEST_CASE("a tracker module plays in the preview: its facts, the visualiser, and to its end", "[ui][qt][preview][audio][module]") {
    Fixture f;
    write_bytes(f.dir / "klisje.mod", fixtures::protracker_mod("Klisje paa klisje", 32));  // 3.84 s
    write(f.dir / "notes.txt", "text");
    f.start();
    f.on();
    f.select("klisje.mod");
    REQUIRE(wait_for([&] { return f.pane().content() == PreviewPane::Content::Audio && f.pane().audio()->is_module(); }));
    ui::AudioView* audio = f.pane().audio();
    CHECK(audio->isVisible());
    CHECK(audio->heading() == QStringLiteral("Klisje paa klisje"));
    CHECK(audio->subheading().contains(QStringLiteral("ProTracker")));
    CHECK_FALSE(audio->playing());
    CHECK(audio->duration() >= 3800);
    CHECK_FALSE(audio->module_player()->audible());  // tests: no sound device, played by the clock
    CHECK(f.pane().info_summary().startsWith(QStringLiteral("MOD · 0:03 · 4 channels · ")));
    CHECK(info_value(f.pane(), QStringLiteral("Title")) == QStringLiteral("Klisje paa klisje"));
    CHECK(info_value(f.pane(), QStringLiteral("Format")).contains(QStringLiteral("ProTracker")));
    CHECK(info_value(f.pane(), QStringLiteral("Channels")) == QStringLiteral("4"));
    CHECK(info_value(f.pane(), QStringLiteral("Patterns")) == QStringLiteral("1"));
    CHECK_FALSE(info_value(f.pane(), QStringLiteral("Samples")).isEmpty());
    CHECK(info_value(f.pane(), QStringLiteral("Sample rate")).isEmpty());  // rendered by us: not the file's

    // play: in time, and the samples heard reach the visualiser (a square wave at 259 Hz)
    auto* play = audio->findChild<QToolButton*>(QStringLiteral("preview-audio-play"));
    REQUIRE(play != nullptr);
    QTest::mouseClick(play, Qt::LeftButton);
    REQUIRE(wait_for([&] { return audio->playing(); }));
    CHECK(play->toolTip() == QStringLiteral("Pause"));
    ui::SpectrumView* bars = audio->spectrum();
    const auto& analyzer = bars->analyzer();
    const auto loudest = [&] {
        const auto& l = analyzer.levels();
        return static_cast<int>(std::max_element(l.begin(), l.end()) - l.begin());
    };
    REQUIRE(wait_for([&] { return bars->animating() && analyzer.rate() == ui::ModulePlayer::RATE &&
                                  analyzer.levels()[static_cast<std::size_t>(loudest())] > 0.6f; }));
    const auto [low, high] = analyzer.band_range(loudest());
    CHECK(low <= 340);   // the fundamental, give or take a band (as the analysis's own tests allow down there)
    CHECK(high >= 200);
    REQUIRE(wait_for([&] { return audio->position() >= 300; }));
    CHECK(audio->position() < 3000);  // not faster than time

    // paused: it stays where it was
    QTest::mouseClick(play, Qt::LeftButton);
    REQUIRE(wait_for([&] { return !audio->playing(); }));
    const qint64 at = audio->position();
    QTest::qWait(200);
    CHECK(audio->position() == at);
    REQUIRE(wait_for([&] { return !bars->animating(); }, 5000));

    // near the end and on: it plays to its end, stops there, and plays again from the start
    audio->seek(3400);
    CHECK(std::abs(audio->position() - 3400) < 200);
    audio->play();
    REQUIRE(wait_for([&] { return !audio->playing(); }, 5000));
    CHECK(audio->module_player()->at_end());
    CHECK(audio->position() == audio->duration());
    const auto time = audio->findChild<QLabel*>(QStringLiteral("preview-audio-time"));
    REQUIRE(time != nullptr);
    CHECK(time->text() == QStringLiteral("0:03 / 0:03"));
    audio->play();
    REQUIRE(wait_for([&] { return audio->playing(); }));
    CHECK(audio->position() < 1000);

    // another file stops it
    f.select("notes.txt");
    REQUIRE(wait_for([&] { return f.pane().content() == PreviewPane::Content::Text; }));
    CHECK_FALSE(audio->is_open());
    CHECK_FALSE(audio->is_module());
    CHECK_FALSE(audio->playing());
    CHECK_FALSE(audio->module_player()->is_open());
}

TEST_CASE("an OctaMED module and an Amiga-named module play", "[ui][qt][preview][audio][module]") {
    Fixture f;
    write_bytes(f.dir / "song.med", fixtures::octamed_mmd0(32));
    write_bytes(f.dir / "MOD.Klisje", fixtures::protracker_mod("prefixed", 16));
    f.start();
    f.on();
    f.select("song.med");
    REQUIRE(wait_for([&] { return f.pane().audio()->is_module(); }));
    CHECK(f.pane().audio()->heading() == QStringLiteral("song.med"));  // no title: its name
    CHECK(info_value(f.pane(), QStringLiteral("Format")).contains(QStringLiteral("OctaMED")));
    f.pane().audio()->play();
    REQUIRE(wait_for([&] { return f.pane().audio()->position() > 100; }));
    f.select("MOD.Klisje");
    REQUIRE(wait_for([&] { return f.pane().audio()->is_module() && f.pane().audio()->heading() == QStringLiteral("prefixed"); }));
    CHECK_FALSE(f.pane().audio()->playing());  // the next file opens paused
    CHECK(info_value(f.pane(), QStringLiteral("Format")).contains(QStringLiteral("ProTracker")));
}

TEST_CASE("a file that isn't a module says so", "[ui][qt][preview][audio][module]") {
    Fixture f;
    write(f.dir / "broken.xm", std::string(4096, 'x'));
    f.start();
    f.on();
    f.select("broken.xm");
    REQUIRE(wait_for([&] { return f.pane().message().contains(QStringLiteral("Cannot play this module")); }));
    CHECK(f.pane().message().startsWith(QStringLiteral("broken.xm\n")));
    CHECK(f.pane().message().contains(QStringLiteral("not a module this player knows")));
    CHECK_FALSE(f.pane().audio()->is_open());
    CHECK_FALSE(f.pane().audio()->isVisible());
}

TEST_CASE("switching the preview off pauses its module", "[ui][qt][preview][audio][module]") {
    Fixture f;
    write_bytes(f.dir / "long.mod", fixtures::protracker_mod("long", 64));
    f.start();
    f.on();
    f.select("long.mod");
    REQUIRE(wait_for([&] { return f.pane().audio()->is_module(); }));
    f.pane().audio()->play();
    REQUIRE(wait_for([&] { return f.pane().audio()->playing(); }));
    f.preview().set_enabled(false);
    REQUIRE(wait_for([&] { return !f.pane().audio()->playing(); }));
    CHECK(f.pane().audio()->module_player()->is_open());  // paused, not closed
}

TEST_CASE("a C64 SID tune plays in the preview: its facts, its songs, its slider", "[ui][qt][preview][audio][sid]") {
    sid::set_song_seconds_for_tests(30);  // else three minutes: long to emulate for a debug build
    Fixture f;
    write_bytes(f.dir / "tone.sid", fixtures::psid("Test Tone", "Fixture Composer", "1986 Fixture Soft", 3));
    write(f.dir / "notes.txt", "text");
    f.start();
    f.on();
    f.select("tone.sid");
    REQUIRE(wait_for([&] { return f.pane().content() == PreviewPane::Content::Audio && f.pane().audio()->is_sid(); }));
    ui::AudioView* audio = f.pane().audio();
    CHECK_FALSE(audio->is_module());
    CHECK(audio->heading() == QStringLiteral("Test Tone"));
    CHECK(audio->subheading() == QStringLiteral("Fixture Composer · PSID · 1986"));
    CHECK_FALSE(audio->playing());
    CHECK(audio->duration() == 30 * 1000);  // the longest it plays
    CHECK(f.pane().info_summary().startsWith(QStringLiteral("SID · 3 songs · ")));
    CHECK(info_value(f.pane(), QStringLiteral("Artist")) == QStringLiteral("Fixture Composer"));
    CHECK(info_value(f.pane(), QStringLiteral("Released")) == QStringLiteral("1986 Fixture Soft"));
    CHECK(info_value(f.pane(), QStringLiteral("Format")) == QStringLiteral("PSID"));
    CHECK(info_value(f.pane(), QStringLiteral("SID chip")) == QStringLiteral("MOS 6581"));
    CHECK(info_value(f.pane(), QStringLiteral("Clock")) == QStringLiteral("PAL"));
    CHECK(info_value(f.pane(), QStringLiteral("Song")) == QStringLiteral("1 of 3"));
    CHECK(info_value(f.pane(), QStringLiteral("Duration")).isEmpty());

    auto* slider = audio->findChild<QSlider*>(QStringLiteral("preview-audio-position"));
    auto* time = audio->findChild<QLabel*>(QStringLiteral("preview-audio-time"));
    auto* previous = audio->findChild<QToolButton*>(QStringLiteral("preview-audio-previous-song"));
    auto* next = audio->findChild<QToolButton*>(QStringLiteral("preview-audio-next-song"));
    auto* song = audio->findChild<QLabel*>(QStringLiteral("preview-audio-song"));
    REQUIRE((slider && time && previous && next && song));
    CHECK(slider->isEnabled());
    CHECK(slider->maximum() == audio->duration());
    CHECK(time->text() == QStringLiteral("0:00 / 0:30"));
    CHECK(previous->isVisible());
    CHECK(next->isVisible());
    CHECK(song->text() == QStringLiteral("1 / 3"));
    CHECK(next->toolTip() == QStringLiteral("Next song"));

    // play: the emulated SID's 255 Hz pulse reaches the visualiser
    audio->play();
    REQUIRE(wait_for([&] { return audio->playing(); }));
    ui::SpectrumView* bars = audio->spectrum();
    const auto& analyzer = bars->analyzer();
    const auto loudest = [&] {
        const auto& l = analyzer.levels();
        return static_cast<int>(std::max_element(l.begin(), l.end()) - l.begin());
    };
    // the tone: 255 Hz (the chip's first click is lower: it may be the loudest for a moment)
    REQUIRE(wait_for([&] {
        const auto [low, high] = analyzer.band_range(loudest());
        return analyzer.rate() == ui::ModulePlayer::RATE &&
               analyzer.levels()[static_cast<std::size_t>(loudest())] > 0.5f && low <= 340 && high >= 200;
    }, 20000));
    REQUIRE(wait_for([&] { return time->text() == QStringLiteral("0:01 / 0:30"); }, 8000));  // shown a few times a second
    CHECK(audio->position() >= 1000);
    CHECK(slider->value() >= 1000);  // the slider goes along
    // a click on the slider's groove goes there, and the tune plays on from there
    const int before = slider->value();
    QTest::mouseClick(slider, Qt::LeftButton, Qt::NoModifier, QPoint(slider->width() * 3 / 4, slider->height() / 2));
    CHECK(std::abs(audio->position() - 22'500) < 1500);  // there, not a step towards it
    CHECK(audio->position() > before + 5000);
    const qint64 there = audio->position();
    REQUIRE(wait_for([&] { return audio->position() > there + 300; }, 60000));
    CHECK(audio->position() < there + 5000);
    CHECK(audio->playing());

    // the next song: from its start, playing on; the information follows
    QTest::mouseClick(next, Qt::LeftButton);
    CHECK(audio->song() == 1);
    CHECK(song->text() == QStringLiteral("2 / 3"));
    CHECK(audio->position() < 500);
    CHECK(audio->playing());
    REQUIRE(wait_for([&] { return info_value(f.pane(), QStringLiteral("Song")) == QStringLiteral("2 of 3"); }));
    // the previous one twice: round to the last
    QTest::mouseClick(previous, Qt::LeftButton);
    QTest::mouseClick(previous, Qt::LeftButton);
    CHECK(song->text() == QStringLiteral("3 / 3"));
    CHECK(audio->playing());

    // another file stops it
    f.select("notes.txt");
    REQUIRE(wait_for([&] { return f.pane().content() == PreviewPane::Content::Text; }));
    CHECK_FALSE(audio->is_open());
    CHECK_FALSE(audio->is_sid());
    CHECK_FALSE(audio->module_player()->is_open());
}

TEST_CASE("a SID tune goes on to its next song, then to the next tune in the list; repeat keeps the song",
          "[ui][qt][preview][audio][sid]") {
    sid::set_song_seconds_for_tests(10);
    Fixture f;
    write_bytes(f.dir / "a.sid", fixtures::psid("First", "", "", 2));
    write(f.dir / "b.txt", "not music");
    write(f.dir / "c.sid", std::string(300, 'x'));  // one that doesn't play is passed over
    write_bytes(f.dir / "d.sid", fixtures::psid("Last", "", "", 1));
    f.start();
    f.on();
    f.select("a.sid");
    ui::AudioView* audio = f.pane().audio();
    REQUIRE(wait_for([&] { return audio->is_sid(); }));
    auto* repeat = audio->findChild<QToolButton*>(QStringLiteral("preview-audio-repeat"));
    REQUIRE(repeat != nullptr);
    CHECK(repeat->isVisible());
    CHECK_FALSE(repeat->isChecked());
    const auto to_the_end = [&] {
        audio->seek(10000 - 300);
        audio->play();
    };
    // repeated: the same song from its start
    QTest::mouseClick(repeat, Qt::LeftButton);
    CHECK(audio->repeat());
    to_the_end();
    REQUIRE(wait_for([&] { return audio->playing() && audio->position() < 5000; }, 60000));
    CHECK(audio->song() == 0);
    // not repeated: the next song
    QTest::mouseClick(repeat, Qt::LeftButton);
    to_the_end();
    REQUIRE(wait_for([&] { return audio->song() == 1 && audio->playing(); }, 60000));
    // after the last one the next tune, selected in the list and playing
    to_the_end();
    REQUIRE(wait_for([&] { return audio->heading() == QStringLiteral("Last") && audio->playing(); }, 60000));
    CHECK(f.preview().shown()->name() == "d.sid");
    CHECK(f.window->tab()->selected_paths() == std::vector<fs::path>{f.dir / "d.sid"});
    // the last in the list: it stops
    to_the_end();
    REQUIRE(wait_for([&] { return audio->position() >= 10000 - 400 && !audio->playing(); }, 60000));
    CHECK(audio->heading() == QStringLiteral("Last"));
    QTest::mouseClick(repeat, Qt::LeftButton);
    f.window.reset();
    sid::set_song_seconds_for_tests(0);
    CHECK(Session::load(f.session_file)->get_bool("preview.repeat_song", false));
}

TEST_CASE("a SID tune with one song has no song buttons; one that isn't says so", "[ui][qt][preview][audio][sid]") {
    Fixture f;
    write_bytes(f.dir / "one.sid", fixtures::psid("", "", "", 1));
    write(f.dir / "broken.sid", std::string(300, 'x'));
    f.start();
    f.on();
    f.select("one.sid");
    REQUIRE(wait_for([&] { return f.pane().audio()->is_sid(); }));
    CHECK(f.pane().audio()->heading() == QStringLiteral("one.sid"));  // no title: its name
    CHECK_FALSE(f.pane().audio()->findChild<QToolButton*>(QStringLiteral("preview-audio-next-song"))->isVisible());
    CHECK(info_value(f.pane(), QStringLiteral("Song")).isEmpty());
    f.select("broken.sid");
    REQUIRE(wait_for([&] { return f.pane().message().contains(QStringLiteral("Cannot play this SID tune")); }));
    CHECK(f.pane().message().startsWith(QStringLiteral("broken.sid\n")));
    CHECK_FALSE(f.pane().audio()->is_open());
}

// Needs a sound device, so it is hidden and run by hand (it plays muted: nothing is heard):
//   build/<preset>/tests/unit/fileem_unit_tests "[.sound]"
// The other tests play modules by the player's clock; only this one goes through a QAudioSink.
TEST_CASE("a module plays through the sound device, muted", "[.sound]") {
    testing::qt_app();
    if (QMediaDevices::defaultAudioOutput().isNull()) {
        SKIP("no sound device");
    }
    ui::AudioView::set_silent_for_tests(false);
    struct Restore {
        ~Restore() { ui::AudioView::set_silent_for_tests(true); }
    } restore;
    ui::AudioView view;
    view.resize(400, 300);
    view.show();
    view.set_muted(true);
    const fixtures::Bytes bytes = fixtures::protracker_mod("sound", 16);  // 1.92 s
    std::string error;
    view.open_module(tracker::Module::load(std::span(bytes.data(), bytes.size()), error), QStringLiteral("sound.mod"));
    REQUIRE(view.is_module());
    REQUIRE(view.module_player()->audible());
    QElapsedTimer clock;
    clock.start();
    view.play();
    REQUIRE(wait_for([&] { return view.position() >= 500; }, 5000));
    // the sink's count of what it played: in time, give or take its buffer
    CHECK(clock.elapsed() >= 400);
    REQUIRE(wait_for([&] { return view.spectrum()->animating() && !view.spectrum()->analyzer().settled(); }));
    // paused, moved and played on: the sink starts again from there
    view.pause();
    view.seek(1000);
    CHECK(std::abs(view.position() - 1000) < 150);
    view.play();
    REQUIRE(wait_for([&] { return view.position() >= 1300; }, 3000));
    REQUIRE(wait_for([&] { return view.module_player()->at_end(); }, 6000));
    CHECK(clock.elapsed() >= 1200);
    CHECK(view.position() == view.duration());
    view.play();  // again from the start, then away
    REQUIRE(wait_for([&] { return view.playing(); }));
    view.close();
    CHECK_FALSE(view.playing());
}

TEST_CASE("the visualiser's bars fall at their own pace and stop the timer when down", "[ui][qt][preview][audio]") {
    testing::qt_app();
    ui::SpectrumView view;
    view.resize(200, 100);
    std::vector<float> tone(spectrum::WINDOW);
    for (std::size_t i = 0; i < tone.size(); ++i) {
        tone[i] = static_cast<float>(std::sin(6.283185307179586 * 1000.0 * static_cast<double>(i) / 44100));
    }
    view.push(tone, 1, 44100);  // hidden: ignored
    CHECK(view.analyzer().settled());
    CHECK_FALSE(view.animating());
    view.show();
    REQUIRE(QTest::qWaitForWindowExposed(&view));
    view.push(tone, 1, 44100);
    CHECK(view.animating());
    view.step_for_tests(0.03);
    CHECK(*std::max_element(view.analyzer().levels().begin(), view.analyzer().levels().end()) > 0.9f);
    view.silence();
    CHECK(view.animating());  // falling
    for (int i = 0; i < 40 && view.animating(); ++i) {
        view.step_for_tests(0.1);
    }
    CHECK_FALSE(view.animating());
    CHECK(view.analyzer().settled());
    view.push(tone, 1, 44100);
    CHECK(view.animating());
    view.hide();  // hidden: stops and forgets
    CHECK_FALSE(view.animating());
    CHECK(view.analyzer().settled());
}
