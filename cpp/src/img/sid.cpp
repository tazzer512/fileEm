#include "img/sid.h"

#include <algorithm>
#include <atomic>
#include <exception>
#include <sidplayfp/SidConfig.h>
#include <sidplayfp/SidInfo.h>
#include <sidplayfp/SidTune.h>
#include <sidplayfp/SidTuneInfo.h>
#include <sidplayfp/sidplayfp.h>
#include <vector>

#include "img/sid_chip.h"

namespace fileem::sid {

struct Tune::Impl {
    sidplayfp engine;
    ChipBuilder builder;
    std::unique_ptr<SidTune> tune;
    std::vector<short> mono;  // what the engine renders, before it becomes float stereo
};

namespace {

/// A header's text: Latin-1 as the files have it (HVSC's convention), as UTF-8, trimmed.
std::string latin1_text(const char* s) {
    std::string out;
    if (s == nullptr) {
        return out;
    }
    for (const char* p = s; *p != 0; ++p) {
        const auto c = static_cast<unsigned char>(*p);
        if (c < 0x80) {
            out += static_cast<char>(c);
        } else {
            out += static_cast<char>(0xC0 | (c >> 6));
            out += static_cast<char>(0x80 | (c & 0x3F));
        }
    }
    while (!out.empty() && (out.back() == ' ' || out.back() == '\t')) {
        out.pop_back();
    }
    std::size_t start = 0;
    while (start < out.size() && (out[start] == ' ' || out[start] == '\t')) {
        ++start;
    }
    return out.substr(start);
}

/// "PlaySID one-file format (PSID)" → "PSID".
std::string short_format(const char* s) {
    const std::string text = latin1_text(s);
    const auto open = text.rfind('(');
    const auto close = text.rfind(')');
    if (open != std::string::npos && close != std::string::npos && close > open + 1) {
        return text.substr(open + 1, close - open - 1);
    }
    return text;
}

std::string chip_name(SidTuneInfo::model_t model) {
    switch (model) {
        case SidTuneInfo::SIDMODEL_6581:
            return "MOS 6581";
        case SidTuneInfo::SIDMODEL_8580:
            return "MOS 8580";
        case SidTuneInfo::SIDMODEL_ANY:
            return "MOS 6581 / 8580";
        default:
            return "";
    }
}

std::string clock_name(SidTuneInfo::clock_t clock) {
    switch (clock) {
        case SidTuneInfo::CLOCK_PAL:
            return "PAL";
        case SidTuneInfo::CLOCK_NTSC:
            return "NTSC";
        case SidTuneInfo::CLOCK_ANY:
            return "PAL / NTSC";
        default:
            return "";
    }
}

std::atomic<int> g_song_seconds{0};  // 0: SONG_SECONDS

constexpr int kDefaultRate = 48000;
constexpr std::size_t kSkipFrames = 4096;    // a step of a seek
constexpr double kSettleSeconds = 1.0;       // rendered with its sound before the place a seek goes to
constexpr int kSilence = 160;                // a chunk whose samples differ by less is silent (of 65536): a voice
                                             // whose gate is shut still leaks about 70

/// A PSID or RSID file that ends before its own C64 data. libsidplayfp trusts the data's place in the header and would
/// read past the end of the file.
bool cut_short(std::span<const std::uint8_t> data) {
    if (data.size() < 4 || data[1] != 'S' || data[2] != 'I' || data[3] != 'D' || (data[0] != 'P' && data[0] != 'R')) {
        return false;  // another format, which the library checks itself
    }
    if (data.size() < 10) {
        return true;
    }
    const std::size_t at = static_cast<std::size_t>(data[6]) << 8 | data[7];
    const bool address_in_data = data[8] == 0 && data[9] == 0;
    return data.size() < at + (address_in_data ? 4 : 2);
}

}  // namespace

int song_seconds() {
    const int tests = g_song_seconds.load();
    return tests > 0 ? tests : SONG_SECONDS;
}

void set_song_seconds_for_tests(int seconds) {
    g_song_seconds.store(seconds);
}

Tune::Tune(std::unique_ptr<Impl> impl) : impl_(std::move(impl)) {}

Tune::~Tune() = default;

std::unique_ptr<Tune> Tune::load(std::span<const std::uint8_t> data, std::string& error) {
    if (data.empty()) {
        error = "the file is empty";
        return nullptr;
    }
    if (data.size() > MAX_SID_BYTES) {
        error = "the file is too big for a SID tune";
        return nullptr;
    }
    if (cut_short(data)) {
        error = "the file is damaged: its music data is missing";
        return nullptr;
    }
    auto impl = std::make_unique<Impl>();
    try {
        impl->tune = std::make_unique<SidTune>(data.data(), static_cast<uint_least32_t>(data.size()));
        if (!impl->tune->getStatus()) {
            error = "not a SID tune this player knows";
            return nullptr;
        }
        impl->builder.create(impl->engine.info().maxsids());
        if (!impl->builder.getStatus()) {
            error = "the SID emulation can't start";
            return nullptr;
        }
        impl->builder.filter(true);
    } catch (const std::exception&) {
        error = "not a SID tune this player knows";
        return nullptr;
    }
    std::unique_ptr<Tune> out(new Tune(std::move(impl)));
    const SidTuneInfo* info = out->impl_->tune->getInfo();
    if (info == nullptr) {
        error = "not a SID tune this player knows";
        return nullptr;
    }
    if (info->compatibility() == SidTuneInfo::COMPATIBILITY_BASIC) {
        error = "it needs the C64's BASIC, which isn't included";
        return nullptr;
    }
    Facts& f = out->facts_;
    const unsigned strings = info->numberOfInfoStrings();
    f.title = strings > 0 ? latin1_text(info->infoString(0)) : std::string();
    f.author = strings > 1 ? latin1_text(info->infoString(1)) : std::string();
    f.released = strings > 2 ? latin1_text(info->infoString(2)) : std::string();
    f.format = short_format(info->formatString());
    f.chip = chip_name(info->sidModel(0));
    f.clock = clock_name(info->clockSpeed());
    f.songs = std::max(1, static_cast<int>(info->songs()));
    f.start_song = std::clamp(static_cast<int>(info->startSong()) - 1, 0, f.songs - 1);
    f.chips = std::max(1, info->sidChips());
    if (!out->start(f.start_song, kDefaultRate)) {
        error = latin1_text(out->impl_->engine.error());
        if (error.empty()) {
            error = "the tune doesn't start";
        }
        return nullptr;
    }
    return out;
}

bool Tune::start(int index, int rate) {
    if (index < 0 || index >= facts_.songs) {
        return false;
    }
    try {
        Impl& i = *impl_;
        i.tune->selectSong(static_cast<unsigned>(index + 1));
        if (rate != rate_) {
            SidConfig cfg;
            cfg.frequency = static_cast<uint_least32_t>(rate);
            cfg.samplingMethod = SidConfig::RESAMPLE_INTERPOLATE;
            cfg.fastSampling = false;
            cfg.playback = SidConfig::MONO;
            cfg.sidEmulation = &i.builder;
            // what the tune doesn't say: a PAL C64 with the first chip
            cfg.defaultC64Model = SidConfig::PAL;
            cfg.defaultSidModel = facts_.chip == "MOS 8580" ? SidConfig::MOS8580 : SidConfig::MOS6581;
            if (!i.engine.config(cfg)) {
                return false;
            }
            rate_ = rate;
        }
        if (!i.engine.load(i.tune.get())) {
            return false;
        }
    } catch (const std::exception&) {
        return false;
    }
    song_ = index;
    rendered_ = 0;
    silent_ = 0;
    return true;
}

bool Tune::select_song(int index) {
    return start(index, rate_ != 0 ? rate_ : kDefaultRate);
}

int Tune::want_channels(bool on) {
    keep_voices_ = on;
    voices_.clear();
    impl_->builder.keep_voices(on ? CHANNEL_STEP : 0);
    return on ? 3 * facts_.chips : 0;
}

std::size_t Tune::render(int rate, float* out, std::size_t frames) {
    if (rate < 8000 || rate > 192000 || out == nullptr || frames == 0) {
        return 0;
    }
    if (rate != rate_ && !start(song_, rate)) {
        return 0;  // the song starts again at the new rate
    }
    const auto second = static_cast<unsigned long long>(rate);
    const unsigned long long end = static_cast<unsigned long long>(song_seconds()) * second;
    if (rendered_ >= end || silent_ >= SILENT_SECONDS * second) {
        return 0;
    }
    // the engine takes no short pieces: what is rendered past the song's end is dropped
    const std::size_t n = std::min<std::size_t>(run(frames), static_cast<std::size_t>(end - rendered_));
    Impl& i = *impl_;
    if (keep_voices_) {
        i.builder.take_voices(n / CHANNEL_STEP, static_cast<std::size_t>(facts_.chips), voices_);
    }
    for (std::size_t k = 0; k < n; ++k) {
        const float v = static_cast<float>(i.mono[k]) / 32768.0f;
        out[2 * k] = v;
        out[2 * k + 1] = v;
    }
    if (n > 0) {
        const auto [low, high] = std::minmax_element(i.mono.begin(), i.mono.begin() + static_cast<std::ptrdiff_t>(n));
        silent_ = *high - *low < kSilence ? silent_ + n : 0;
    }
    rendered_ += n;
    return n;
}

std::size_t Tune::run(std::size_t frames) {
    Impl& i = *impl_;
    i.mono.resize(frames);
    try {
        return std::min<std::size_t>(i.engine.play(i.mono.data(), static_cast<uint_least32_t>(frames)), frames);
    } catch (const std::exception&) {
        return 0;
    }
}

double Tune::seek(double seconds, const std::function<bool()>& stop) {
    const auto target = static_cast<unsigned long long>(std::clamp(seconds, 0.0, double(song_seconds())) * rate_);
    if (target < rendered_ && !start(song_, rate_)) {
        return position();
    }
    silent_ = 0;
    const auto settle = static_cast<unsigned long long>(kSettleSeconds * rate_);
    impl_->builder.skip(rendered_ + settle < target);
    while (rendered_ + kSkipFrames <= target && !(stop && stop())) {
        if (rendered_ + settle >= target) {
            impl_->builder.skip(false);
        }
        const std::size_t n = run(kSkipFrames);
        if (n == 0) {
            break;
        }
        rendered_ += n;
    }
    impl_->builder.skip(false);
    return position();
}

double Tune::position() const {
    return rate_ > 0 ? static_cast<double>(rendered_) / rate_ : 0.0;
}

}  // namespace fileem::sid
