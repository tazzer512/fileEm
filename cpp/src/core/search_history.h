#pragma once
// The last 15 search patterns, newest first, shared by every search window (port of
// SearchHistory). Each change goes into the session (`search.history.<i>`); Autosave writes it.

#include <string>
#include <string_view>
#include <vector>

#include "core/session.h"

namespace fileem {

class SearchHistory {
public:
    static constexpr std::size_t kMax = 15;

    explicit SearchHistory(Session& session);

    /// Newest first.
    const std::vector<std::string>& items() const { return items_; }
    /// Puts `pattern` first (moving it up when it was used before), keeping the newest kMax.
    /// Blank patterns are ignored; the pattern is stripped.
    void add(std::string_view pattern);

private:
    Session& session_;
    std::vector<std::string> items_;
};

}  // namespace fileem
