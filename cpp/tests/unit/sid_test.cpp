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
    CHECK_FALSE(tune->can_seek());  // no length, no seeking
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
    CHECK(tune->seek(30) == tune->position());  // no seeking: it stays
    std::vector<float> buf(64);
    CHECK(tune->render(0, buf.data(), 32) == 0);
    CHECK(tune->render(48000, nullptr, 32) == 0);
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
