#pragma once
// The last 15 search patterns, newest first, shared by every search window (port of
// SearchHistory). Each change goes into the session (`search.history.<i>`); Autosave writes it.
// The same list under another key prefix keeps the Run command history (`run.history.<i>`, C++ only).

#include <string>
#include <string_view>
#include <vector>

#include "core/session.h"

namespace fileem {

class SearchHistory {
public:
    static constexpr std::size_t kMax = 15;

    static constexpr std::string_view kSearchPrefix = "search.history.";

    /// The list kept under `<prefix><i>` (i = 0 newest).
    explicit SearchHistory(Session& session, std::string prefix = std::string(kSearchPrefix));

    /// Newest first.
    const std::vector<std::string>& items() const { return items_; }
    /// Puts `pattern` first (moving it up when it was used before), keeping the newest kMax.
    /// Blank patterns are ignored; the pattern is stripped.
    void add(std::string_view pattern);

private:
    Session& session_;
    std::string prefix_;
    std::vector<std::string> items_;
};

}  // namespace fileem
