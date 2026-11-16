#include "core/search_history.h"

#include <algorithm>

#include "core/text.h"

namespace fileem {

namespace {
constexpr std::string_view kPrefix = "search.history.";
}

SearchHistory::SearchHistory(Session& session) : session_(session) {
    for (std::size_t i = 0; i < kMax; ++i) {
        const auto p = session_.get(std::string(kPrefix) + std::to_string(i));
        if (p && !text::is_blank(*p)) {
            const std::string stripped = text::strip(*p);
            if (std::find(items_.begin(), items_.end(), stripped) == items_.end()) {
                items_.push_back(stripped);
            }
        }
    }
}

void SearchHistory::add(std::string_view pattern) {
    if (text::is_blank(pattern)) {
        return;
    }
    const std::string p = text::strip(pattern);
    if (!items_.empty() && items_.front() == p) {
        return;
    }
    items_.erase(std::remove(items_.begin(), items_.end(), p), items_.end());
    items_.insert(items_.begin(), p);
    if (items_.size() > kMax) {
        items_.resize(kMax);
    }
    session_.remove_prefix(kPrefix);
    for (std::size_t i = 0; i < items_.size(); ++i) {
        session_.put(std::string(kPrefix) + std::to_string(i), items_[i]);
    }
}

}  // namespace fileem
