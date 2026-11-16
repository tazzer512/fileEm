#include "core/nav_history.h"

namespace fileem {

void NavHistory::push(const std::filesystem::path& dir) {
    if (index_ >= 0 && entries_[static_cast<std::size_t>(index_)] == dir) {
        return;
    }
    entries_.resize(static_cast<std::size_t>(index_ + 1));
    entries_.push_back(dir);
    if (entries_.size() > kMax) {
        entries_.erase(entries_.begin());
    }
    index_ = static_cast<long>(entries_.size()) - 1;
}

}  // namespace fileem
