// C64 SID tunes (img/sid through libsidplayfp with reSIDfp, and core/file_types' SID extensions).
#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <string>
#include <vector>

#include "core/file_types.h"
#include "fixtures.h"
#include "img/sid.h"

using namespace fileem;

namespace {

std::unique_ptr<sid::Tune> load(const fixtures::Bytes& bytes, std::string& error) {
    return sid::Tune::load(std::span(bytes.data(), bytes.size()), error);
}

/// `seconds` of the tune at `rate`, left channel only (the C64 is mono: both the same).
std::vector<float> render(sid::Tune& tune, int rate, double seconds, bool* same_sides = nullptr) {
    const auto frames = static_cast<std::size_t>(rate * seconds);
    std::vector<float> stereo(frames * 2);
    std::size_t done = 0;
    while (done < frames) {
        const std::size_t n = tune.render(rate, stereo.data() + done * 2, std::min<std::size_t>(4096, frames - done));
        REQUIRE(n > 0);
        done += n;
    }
    std::vector<float> left(frames);
    bool same = true;
    for (std::size_t i = 0; i < frames; ++i) {
        left[i] = stereo[2 * i];
        same = same && stereo[2 * i] == stereo[2 * i + 1];
    }
    if (same_sides != nullptr) {
        *same_sides = same;
    }
    return left;
}

/// The pitch of a steady tone: crossings of its mean, over its second half (the start may still be settling).
double pitch(const std::vector<float>& samples, int rate) {
    const std::size_t from = samples.size() / 2;
    double mean = 0;
    for (std::size_t i = from; i < samples.size(); ++i) {
        mean += samples[i];
    }
    mean /= static_cast<double>(samples.size() - from);
    int crossings = 0;
    for (std::size_t i = from + 1; i < samples.size(); ++i) {
        if ((samples[i - 1] - mean < 0) != (samples[i] - mean < 0)) {
            ++crossings;
        }
    }
    const double seconds = static_cast<double>(samples.size() - from) / rate;
    return crossings / 2.0 / seconds;
}

double peak_to_peak(const std::vector<float>& samples) {
    float lo = 0;
    float hi = 0;
    for (const float s : samples) {
        lo = std::min(lo, s);
        hi = std::max(hi, s);
    }
    return static_cast<double>(hi - lo);
}

}  // namespace

TEST_CASE("a PSID tune: what it says about itself", "[sid]") {
    std::string error;
    auto tune = load(fixtures::psid("Test Tone", "Fixture Composer", "1986 Fixture Soft", 3), error);
    REQUIRE(tune);
    CHECK(error.empty());
    const sid::Facts& f = tune->facts();
    CHECK(f.title == "Test Tone");
    CHECK(f.author == "Fixture Composer");
    CHECK(f.released == "1986 Fixture Soft");
    CHECK(f.format == "PSID");
    CHECK(f.chip == "MOS 6581");
    CHECK(f.clock == "PAL");
    CHECK(f.songs == 3);
    CHECK(f.start_song == 0);
    CHECK(f.chips == 1);
    CHECK(tune->songs() == 3);
    CHECK(tune->song() == 0);
    CHECK(tune->can_seek());
}

TEST_CASE("a SID tune plays its songs: the C64's code sets the SID's pitch", "[sid]") {
    std::string error;
    auto tune = load(fixtures::psid("Two tones", "", "", 2), error);
    REQUIRE(tune);
    bool same_sides = false;
    const std::vector<float> first = render(*tune, 48000, 1.0, &same_sides);
    CHECK(same_sides);
    CHECK(peak_to_peak(first) > 0.1);
    const double low = pitch(first, 48000);
    INFO("song 1: " << low << " Hz");
    CHECK(std::abs(low - 255.6) < 8);
    CHECK(std::abs(tune->position() - 1.0) < 0.01);

    // song 2 starts from its start, an octave up
    REQUIRE(tune->select_song(1));
    CHECK(tune->song() == 1);
    CHECK(tune->position() == 0.0);
    const double high = pitch(render(*tune, 48000, 1.0), 48000);
    INFO("song 2: " << high << " Hz");
    CHECK(std::abs(high - 511.2) < 12);
    CHECK_FALSE(tune->select_song(2));  // there are only two
    CHECK_FALSE(tune->select_song(-1));
    CHECK(tune->song() == 1);

    // another rate: the same song, from its start, at the same pitch
    const double again = pitch(render(*tune, 44100, 1.0), 44100);
    CHECK(std::abs(again - 511.2) < 12);
    std::vector<float> buf(64);
    CHECK(tune->render(0, buf.data(), 32) == 0);
    CHECK(tune->render(48000, nullptr, 32) == 0);
}

TEST_CASE("a SID tune goes to any place in its song and sounds the same from there", "[sid]") {
    std::string error;
    auto tune = load(fixtures::psid("Two tones", "", "", 2), error);
    REQUIRE(tune);
    REQUIRE(tune->select_song(1));
    CHECK(std::abs(tune->seek(12) - 12) < 0.2);
    CHECK(tune->position() == tune->seek(12));  // there already
    const std::vector<float> there = render(*tune, 48000, 0.5);
    CHECK(std::abs(pitch(there, 48000) - 511.2) < 12);
    CHECK(peak_to_peak(there) > 0.1);
    // back: from the start again
    CHECK(std::abs(tune->seek(4) - 4) < 0.2);
    CHECK(tune->song() == 1);
    CHECK(std::abs(pitch(render(*tune, 48000, 0.5), 48000) - 511.2) < 12);
    // left on the way when something newer waits
    int asked = 0;
    const double left_at = tune->seek(170, [&] { return ++asked > 20; });
    CHECK(left_at > 4.5);
    CHECK(left_at < 10);
}

TEST_CASE("a SID song ends: after its longest time, or once it is silent", "[sid]") {
    std::string error;
    auto tune = load(fixtures::psid("Long", "", "", 1), error);
    REQUIRE(tune);
    CHECK(sid::song_seconds() == sid::SONG_SECONDS);
    CHECK(sid::SONG_SECONDS == 180);
    sid::set_song_seconds_for_tests(8);
    CHECK(tune->seek(1e9) <= 8);
    CHECK(tune->seek(7.5) > 7.4);
    std::vector<float> buf(2 * 4096);
    std::size_t frames = 0;
    for (std::size_t n = 1; n > 0;) {
        n = tune->render(48000, buf.data(), 4096);
        frames += n;
        REQUIRE(frames < 48000);
    }
    CHECK(frames > 0);
    CHECK(tune->render(48000, buf.data(), 4096) == 0);
    sid::set_song_seconds_for_tests(0);

    fixtures::Bytes quiet = fixtures::psid("Quiet", "", "", 1);
    quiet[quiet.size() - 6] = 0x40;  // the gate stays shut: no sound at all
    auto silent = load(quiet, error);
    REQUIRE(silent);
    frames = 0;
    for (std::size_t n = 1; n > 0;) {
        n = silent->render(48000, buf.data(), 4096);
        frames += n;
        REQUIRE(frames < 48000 * (sid::SILENT_SECONDS + 1));
    }
    CHECK(frames >= 48000 * sid::SILENT_SECONDS);
}

TEST_CASE("a SID tune's three voices apart: the one that plays moves, at its pitch", "[sid]") {
    std::string error;
    auto tune = load(fixtures::psid("Tone", "", "", 1), error);
    REQUIRE(tune);
    std::vector<float> buf(2 * 4096);
    tune->render(48000, buf.data(), 4096);
    CHECK(tune->channel_samples().empty());  // not asked for
    REQUIRE(tune->want_channels(true) == 3);
    std::vector<std::vector<float>> voices(3);
    for (int i = 0; i < 6; ++i) {
        REQUIRE(tune->render(48000, buf.data(), 4096) == 4096);
        const auto apart = tune->channel_samples();
        REQUIRE(apart.size() == 3 * 4096 / music::Source::CHANNEL_STEP);
        for (std::size_t k = 0; k < apart.size(); ++k) {
            voices[k % 3].push_back(apart[k]);
        }
    }
    // the tune wrote its notes before the voices were kept: they were followed all along
    CHECK(peak_to_peak(voices[0]) > 1.5);
    CHECK(std::abs(pitch(voices[0], 12000) - 255.6) < 12);
    CHECK(peak_to_peak(voices[1]) == 0);
    CHECK(peak_to_peak(voices[2]) == 0);
    CHECK(tune->want_channels(false) == 0);
}

TEST_CASE("a SID tune's texts are Latin-1, shown as UTF-8", "[sid]") {
    std::string error;
    auto tune = load(fixtures::psid("M\xF6tley Tune  ", "J\xFCrgen", "1987 \xA9 Somebody", 1), error);
    REQUIRE(tune);
    CHECK(tune->facts().title == "M\xC3\xB6tley Tune");
    CHECK(tune->facts().author == "J\xC3\xBCrgen");
    CHECK(tune->facts().released == "1987 \xC2\xA9 Somebody");
}

TEST_CASE("what isn't a SID tune is refused with a reason, never thrown", "[sid]") {
    std::string error;
    CHECK_FALSE(load({}, error));
    CHECK(error == "the file is empty");
    error.clear();
    CHECK_FALSE(load(fixtures::text("PSID? no, just some words, and long enough to have a header's length of them, "
                                    "and then some more words to be sure it is longer than a header"),
                     error));
    CHECK_FALSE(error.empty());
    error.clear();
    CHECK_FALSE(load(fixtures::Bytes(sid::MAX_SID_BYTES + 1, 0), error));
    CHECK(error == "the file is too big for a SID tune");
    // the header puts the music data past the end of the file: the library would read there
    const fixtures::Bytes whole = fixtures::psid("cut", "", "", 2);
    fixtures::Bytes elsewhere = whole;
    for (const std::size_t at : {whole.size() - 1, whole.size(), whole.size() + 1, std::size_t{0xFFFF}}) {
        elsewhere[6] = static_cast<std::uint8_t>(at >> 8);
        elsewhere[7] = static_cast<std::uint8_t>(at & 0xFF);
        error.clear();
        CHECK_FALSE(load(elsewhere, error));
        CHECK(error == "the file is damaged: its music data is missing");
    }
    // cut short at every length: refused or played, never a crash
    for (std::size_t n = 1; n < whole.size(); ++n) {
        const fixtures::Bytes cut(whole.begin(), whole.begin() + static_cast<std::ptrdiff_t>(n));
        std::string why;
        if (auto tune = load(cut, why)) {
            std::vector<float> buf(2 * 512);
            (void)tune->render(48000, buf.data(), 512);
        } else {
            CHECK_FALSE(why.empty());
        }
    }
}

TEST_CASE("SID files are Audio and their own kind", "[sid]") {
    for (const char* e : {"sid", "psid", "rsid"}) {
        CHECK(file_types::is_sid(e));
        CHECK(file_types::category(e, false) == file_types::Category::Audio);
        CHECK_FALSE(file_types::is_module(e));
    }
    CHECK_FALSE(file_types::is_sid("mod"));
    CHECK_FALSE(file_types::is_sid(""));
}
