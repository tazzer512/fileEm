#include "core/list_status.h"

#include "core/formats.h"

namespace fileem::list_status {

std::string text(const Counts& c) {
    std::string out = formats::count(static_cast<std::int64_t>(c.shown)) + (c.shown == 1 ? " item" : " items");
    if (c.all > c.shown) {
        out += " (" + formats::count(static_cast<std::int64_t>(c.all - c.shown)) +
               (c.filtering ? " filtered out)" : " hidden)");
    }
    if (c.selected > 0) {
        out += "     " + formats::count(static_cast<std::int64_t>(c.selected)) + " selected";
        if (c.selected_bytes > 0) {
            out += "  \xC2\xB7  " + formats::size(c.selected_bytes);
        }
    }
    if (c.free >= 0) {
        out += "     " + formats::size(c.free) + " free";
    }
    return out;
}

}  // namespace fileem::list_status

namespace fileem {

std::string TypeAhead::type(std::string_view character, Clock::time_point now) {
    if (now - last_ > kTimeout) {
        prefix_.clear();
    }
    last_ = now;
    if (prefix_.empty() && character == " ") {
        return {};
    }
    prefix_ += character;
    return prefix_;
}

}  // namespace fileem
