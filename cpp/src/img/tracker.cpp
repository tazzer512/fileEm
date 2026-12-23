#include "img/tracker.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <exception>
#include <libopenmpt/libopenmpt.hpp>
#include <libopenmpt/libopenmpt_ext.hpp>
#include <ostream>
#include <vector>

namespace fileem::tracker {

struct Module::Impl {
    /// libopenmpt's log, which nobody reads: a stream without a buffer drops what is written to it. Declared before
    /// the module, which keeps a reference to it.
    std::ostream quiet{nullptr};
    std::unique_ptr<openmpt::module> mod;

    // For the channels apart: the module once more for every channel, with the others silent. libopenmpt mixes them
    // before anything can be taken from it. At a low rate, so all of them together cost less than the music itself.
    std::vector<std::byte> bytes;  // kept only when there is room for that
    std::vector<std::unique_ptr<openmpt::module_ext>> tracks;
    std::vector<float> channels;  // of the last render()
    std::vector<float> track;     // one track's
    void drop_tracks() {
        tracks.clear();
        channels.clear();
    }
};

namespace {

std::string trimmed(std::string s) {
    const auto space = [](unsigned char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == 0; };
    while (!s.empty() && space(static_cast<unsigned char>(s.back()))) {
        s.pop_back();
    }
    std::size_t start = 0;
    while (start < s.size() && space(static_cast<unsigned char>(s[start]))) {
        ++start;
    }
    return s.substr(start);
}

std::string meta(const openmpt::module& m, const char* key) {
    try {
        return trimmed(m.get_metadata(key));
    } catch (const std::exception&) {
        return {};
    }
}

/// The most memory the modules for the separate channels may take, about (a module's bytes for each).
constexpr std::size_t kMaxTrackBytes = 48u * 1024 * 1024;

}  // namespace

std::vector<std::string> supported_extensions() {
    std::vector<std::string> out = openmpt::get_supported_extensions();
    for (std::string& e : out) {
        std::transform(e.begin(), e.end(), e.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    }
    return out;
}

Module::Module(std::unique_ptr<Impl> impl) : impl_(std::move(impl)) {}

Module::~Module() = default;

std::unique_ptr<Module> Module::load(std::span<const std::uint8_t> data, std::string& error) {
    if (data.empty()) {
        error = "the file is empty";
        return nullptr;
    }
    if (data.size() > MAX_MODULE_BYTES) {
        error = "the file is too big for a module";
        return nullptr;
    }
    auto impl = std::make_unique<Impl>();
    try {
        const auto* bytes = reinterpret_cast<const std::byte*>(data.data());
        impl->mod = std::make_unique<openmpt::module>(bytes, bytes + data.size(), impl->quiet);
        impl->mod->set_repeat_count(0);  // once through, then the end
    } catch (const std::exception&) {
        error = "not a module this player knows";
        return nullptr;
    }
    std::unique_ptr<Module> out(new Module(std::move(impl)));
    const openmpt::module& m = *out->impl_->mod;
    Facts& f = out->facts_;
    f.title = meta(m, "title");
    f.artist = meta(m, "artist");
    f.format = meta(m, "type_long");
    if (const std::string original = meta(m, "originaltype_long"); !original.empty()) {
        f.format = original + " (" + f.format + ")";  // a converted module: "Impulse Tracker (MO3)"
    }
    if (const std::string container = meta(m, "container_long"); !container.empty()) {
        f.format += ", in " + container;
    }
    f.tracker = meta(m, "tracker");
    f.date = meta(m, "date");
    try {
        const double seconds = m.get_duration_seconds();
        f.duration_ms = std::isfinite(seconds) && seconds > 0 ? std::llround(seconds * 1000.0) : 0;
        f.channels = std::max(0, m.get_num_channels());
        f.patterns = std::max(0, m.get_num_patterns());
        f.orders = std::max(0, m.get_num_orders());
        f.instruments = std::max(0, m.get_num_instruments());
        f.samples = std::max(0, m.get_num_samples());
        f.subsongs = std::max(0, m.get_num_subsongs());
    } catch (const std::exception&) {
        // what it couldn't count stays 0
    }
    if (f.channels > 0 && f.channels <= MAX_CHANNELS && data.size() * static_cast<std::size_t>(f.channels) <= kMaxTrackBytes) {
        const auto* bytes = reinterpret_cast<const std::byte*>(data.data());
        out->impl_->bytes.assign(bytes, bytes + data.size());
    }
    return out;
}

std::size_t Module::render(int rate, float* out, std::size_t frames) {
    if (rate < 8000 || rate > 192000 || out == nullptr || frames == 0) {
        return 0;
    }
    try {
        const std::size_t n = impl_->mod->read_interleaved_stereo(rate, frames, out);
        const std::size_t some = n / CHANNEL_STEP;
        const std::size_t tracks = impl_->tracks.size();
        impl_->channels.assign(some * tracks, 0.0F);
        impl_->track.resize(some);
        for (std::size_t t = 0; t < tracks; ++t) {
            const std::size_t got = impl_->tracks[t]->read(rate / static_cast<int>(CHANNEL_STEP), some, impl_->track.data());
            for (std::size_t i = 0; i < got; ++i) {
                impl_->channels[i * tracks + t] = impl_->track[i];
            }
        }
        return n;
    } catch (const std::exception&) {
        impl_->channels.clear();
        return 0;  // a module that breaks while playing ends there
    }
}

int Module::want_channels(bool on) {
    impl_->drop_tracks();
    if (!on || impl_->bytes.empty()) {
        return 0;
    }
    try {
        for (int t = 0; t < facts_.channels; ++t) {
            auto m = std::make_unique<openmpt::module_ext>(impl_->bytes.data(), impl_->bytes.size(), impl_->quiet);
            m->set_repeat_count(0);
            auto* mixer = static_cast<openmpt::ext::interactive*>(m->get_interface(openmpt::ext::interactive_id));
            if (mixer == nullptr) {
                impl_->drop_tracks();
                return 0;
            }
            for (int other = 0; other < facts_.channels; ++other) {
                mixer->set_channel_mute_status(other, other != t);
            }
            impl_->tracks.push_back(std::move(m));
        }
        follow(position());
    } catch (const std::exception&) {
        impl_->drop_tracks();
    }
    return static_cast<int>(impl_->tracks.size());
}

/// Brings the tracks to where the module is.
void Module::follow(double seconds) {
    constexpr int kRate = 12000;
    std::vector<float> dropped(4096);
    for (const auto& t : impl_->tracks) {
        t->set_position_seconds(seconds);  // to the start of its row
        const double behind = seconds - t->get_position_seconds();
        for (auto left = static_cast<std::size_t>(std::clamp(behind, 0.0, 2.0) * kRate); left > 0;) {
            const std::size_t got = t->read(kRate, std::min(left, dropped.size()), dropped.data());
            if (got == 0) {
                break;
            }
            left -= got;
        }
    }
}

std::span<const float> Module::channel_samples() const {
    return impl_->channels;
}

double Module::seek(double seconds, const std::function<bool()>&) {
    try {
        const double went = impl_->mod->set_position_seconds(std::isfinite(seconds) ? std::max(0.0, seconds) : 0.0);
        follow(went);
        return went;
    } catch (const std::exception&) {
        return position();
    }
}

double Module::position() const {
    try {
        return impl_->mod->get_position_seconds();
    } catch (const std::exception&) {
        return 0.0;
    }
}

}  // namespace fileem::tracker
