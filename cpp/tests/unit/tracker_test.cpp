// Tracker modules (img/tracker through libopenmpt, and the module extensions of core/file_types).
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <set>
#include <string>
#include <vector>

#include "core/file_types.h"
#include "fixtures.h"
#include "img/tracker.h"

using namespace fileem;

namespace {

std::unique_ptr<tracker::Module> load(const fixtures::Bytes& bytes, std::string& error) {
    return tracker::Module::load(std::span(bytes.data(), bytes.size()), error);
}

/// Renders the module to its end at `rate`; all of its samples.
std::vector<float> render_all(tracker::Module& m, int rate) {
    std::vector<float> all;
    std::vector<float> chunk(2 * 4096);
    for (int guard = 0; guard < 10000; ++guard) {
        const std::size_t n = m.render(rate, chunk.data(), 4096);
        all.insert(all.end(), chunk.begin(), chunk.begin() + static_cast<std::ptrdiff_t>(n * 2));
        if (n < 4096) {
            break;
        }
    }
    return all;
}

float peak(const std::vector<float>& samples) {
    float p = 0;
    for (const float s : samples) {
        p = std::max(p, std::abs(s));
    }
    return p;
}

}  // namespace

TEST_CASE("a ProTracker module: what it says, and it plays once to its end", "[tracker]") {
    std::string error;
    auto m = load(fixtures::protracker_mod("Klisje paa klisje", 8), error);
    REQUIRE(m);
    CHECK(error.empty());
    const tracker::Facts& f = m->facts();
    CHECK(f.title == "Klisje paa klisje");
    CHECK(f.format.find("ProTracker") != std::string::npos);
    CHECK(f.channels == 4);
    CHECK(f.patterns == 1);
    CHECK(f.orders == 1);
    CHECK(f.samples >= 1);
    CHECK(f.subsongs == 1);
    // speed 6 at 125 BPM: a row is 0.12 s; the pattern break ends it after 8 rows
    CHECK(std::abs(f.duration_ms - 960) <= 30);

    // rendered: those rows and the last row's tail (libopenmpt plays on to the end of a tick, about 0.1 s here)
    const std::vector<float> all = render_all(*m, 48000);
    const double seconds = static_cast<double>(all.size() / 2) / 48000.0;
    CHECK(seconds >= 0.95);
    CHECK(seconds < 1.12);
    CHECK(peak(all) > 0.05f);  // the square wave sounds
    std::vector<float> after(64, 1.0f);
    CHECK(m->render(48000, after.data(), 32) == 0);  // past the end: nothing, it doesn't repeat
}

TEST_CASE("a module seeks, and renders at any usual rate", "[tracker]") {
    std::string error;
    auto m = load(fixtures::protracker_mod("seek", 32), error);
    REQUIRE(m);
    CHECK(std::abs(m->facts().duration_ms - 3840) <= 50);
    CHECK(m->position() == 0.0);
    const double went = m->seek(2.0);
    CHECK(std::abs(went - 2.0) < 0.15);
    CHECK(std::abs(m->position() - went) < 0.01);
    const std::vector<float> rest = render_all(*m, 44100);
    const double rest_seconds = static_cast<double>(rest.size() / 2) / 44100.0;
    CHECK(rest_seconds >= 3.84 - went - 0.02);
    CHECK(rest_seconds < 3.84 - went + 0.16);
    m->seek(-5);  // before the start: the start
    CHECK(m->position() < 0.01);
    m->seek(1e9);  // past the end: no further than the end
    CHECK(m->position() <= 3.9);
    std::vector<float> buf(64);
    CHECK(m->render(0, buf.data(), 32) == 0);  // a rate nobody plays: nothing
    CHECK(m->render(48000, nullptr, 32) == 0);
}

TEST_CASE("an OctaMED module plays", "[tracker]") {
    std::string error;
    auto m = load(fixtures::octamed_mmd0(16), error);
    REQUIRE(m);
    const tracker::Facts& f = m->facts();
    CHECK(f.format.find("OctaMED") != std::string::npos);
    CHECK(f.channels == 4);
    CHECK(f.duration_ms > 0);
    const std::vector<float> all = render_all(*m, 48000);
    CHECK(!all.empty());
    CHECK(peak(all) > 0.05f);
}

TEST_CASE("what isn't a module is refused with a reason, never thrown", "[tracker]") {
    std::string error;
    CHECK_FALSE(load({}, error));
    CHECK(error == "the file is empty");
    error.clear();
    CHECK_FALSE(load(fixtures::text("just some words, not music at all, long enough to look at"), error));
    CHECK(error == "not a module this player knows");
    error.clear();
    fixtures::Bytes noise(5000);
    for (std::size_t i = 0; i < noise.size(); ++i) {
        noise[i] = static_cast<std::uint8_t>((i * 7919u + 13u) % 251u);
    }
    CHECK_FALSE(load(noise, error));
    CHECK_FALSE(error.empty());
    // a module cut short: refused or played, but never a crash (each length of its head)
    const fixtures::Bytes whole = fixtures::octamed_mmd0(8);
    for (std::size_t n = 1; n < whole.size(); n += 13) {
        const fixtures::Bytes cut(whole.begin(), whole.begin() + static_cast<std::ptrdiff_t>(n));
        std::string why;
        if (auto m = load(cut, why)) {
            render_all(*m, 48000);
        } else {
            CHECK_FALSE(why.empty());
        }
    }
}

TEST_CASE("the module extensions are libopenmpt's, Audio, and Amiga prefixes name them", "[tracker]") {
    const std::vector<std::string> known = tracker::supported_extensions();
    const std::set<std::string> lib(known.begin(), known.end());
    for (const std::string& e : file_types::module_extensions()) {
        INFO(e);
        // OctaMED's MMD0..MMD3 names aren't in libopenmpt's list: it knows them by their content (tested above)
        CHECK((lib.count(e) == 1 || e.starts_with("mmd")));
        CHECK(file_types::is_module(e));
        CHECK(file_types::category(e, false) == file_types::Category::Audio);
    }
    for (const char* e : {"mod", "med", "xm", "s3m", "it", "mmd0", "okt"}) {
        CHECK(file_types::is_module(e));
    }
    for (const char* e : {"mp3", "wav", "stp", "mus", "txt", ""}) {
        CHECK_FALSE(file_types::is_module(e));
    }
    CHECK(file_types::module_prefix("MOD.Klisje") == "mod");
    CHECK(file_types::module_prefix("med.song") == "med");
    CHECK(file_types::module_prefix("okt.tune.bak") == "okt");
    CHECK(file_types::module_prefix("mod.") == "");
    CHECK(file_types::module_prefix("model.txt") == "");
    CHECK(file_types::module_prefix("xm.tune") == "");  // only the Amiga's three
    CHECK(file_types::module_prefix("mod") == "");
}

TEST_CASE("a module's channels apart: together they are the music, also after a seek", "[tracker]") {
    std::string error;
    auto m = load(fixtures::protracker_mod("apart", 32), error);
    REQUIRE(m);
    const int channels = m->facts().channels;
    REQUIRE(channels == 4);
    std::vector<float> buf(2 * 4096);
    REQUIRE(m->render(48000, buf.data(), 4096) == 4096);
    CHECK(m->channel_samples().empty());  // not asked for
    REQUIRE(m->want_channels(true) == channels);
    for (const bool moved : {false, true}) {
        if (moved) {
            m->seek(1.0);
        }
        double loudest = 0;
        for (int i = 0; i < 6; ++i) {
            REQUIRE(m->render(48000, buf.data(), 4096) == 4096);
            const auto apart = m->channel_samples();
            REQUIRE(apart.size() == static_cast<std::size_t>(channels) * 1024);
            for (const float v : apart) {
                loudest = std::max(loudest, std::abs(static_cast<double>(v)));
            }
        }
        CHECK(loudest > 0.05);
    }
    CHECK(m->want_channels(false) == 0);
    REQUIRE(m->render(48000, buf.data(), 4096) > 0);
    CHECK(m->channel_samples().empty());
}
