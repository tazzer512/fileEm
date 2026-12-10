#include "img/tracker.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <exception>
#include <libopenmpt/libopenmpt.hpp>
#include <ostream>

namespace fileem::tracker {

struct Module::Impl {
    /// libopenmpt's log, which nobody reads: a stream without a buffer drops what is written to it. Declared before
    /// the module, which keeps a reference to it.
    std::ostream quiet{nullptr};
    std::unique_ptr<openmpt::module> mod;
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
    return out;
}

std::size_t Module::render(int rate, float* out, std::size_t frames) {
    if (rate < 8000 || rate > 192000 || out == nullptr || frames == 0) {
        return 0;
    }
    try {
        return impl_->mod->read_interleaved_stereo(rate, frames, out);
    } catch (const std::exception&) {
        return 0;  // a module that breaks while playing ends there
    }
}

double Module::seek(double seconds) {
    try {
        return impl_->mod->set_position_seconds(std::isfinite(seconds) ? std::max(0.0, seconds) : 0.0);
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
