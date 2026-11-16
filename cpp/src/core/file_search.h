#pragma once
// Finds files and folders by name in a folder and everything below it (port of FileSearch). Patterns
// use the wildcards `*` (any text) and `?` (one character) and ignore case. Several can be given,
// separated by spaces or `;` (`*.jpg *.png`); `!` in front excludes (`a*.* !*.mp3`). A pattern
// without wildcards matches anywhere in the name, like Explorer's search box. Links are not
// followed; unreadable folders are reported and skipped. No Qt.
#include <filesystem>
#include <optional>
#include <stop_token>
#include <string>
#include <string_view>
#include <vector>

#include "core/file_entry.h"

namespace fileem::file_search {

/// The name test of a pattern: a name matches when it matches any plain term and no `!` term; with
/// only `!` terms, everything else matches.
class Matcher {
public:
    bool operator()(std::string_view name) const;

private:
    friend std::optional<Matcher> matcher(std::string_view pattern);
    std::vector<std::vector<char32_t>> include_;
    std::vector<std::vector<char32_t>> exclude_;
};

/// The name test for `pattern`; nullopt when it has nothing to look for. Terms are separated by
/// spaces or `;`; quotes keep spaces in a term (`"my file*"`, `!"old copy"`).
std::optional<Matcher> matcher(std::string_view pattern);

/// Splits at spaces and `;` outside quotes; the quotes themselves are dropped.
std::vector<std::string> terms(std::string_view pattern);

/// What a search reports, on the searching thread.
class Listener {
public:
    virtual ~Listener() = default;
    virtual void found(const FileEntry& entry) = 0;
    /// A folder is about to be searched (for progress).
    virtual void entering(const std::filesystem::path& /*dir*/) {}
    /// A folder that couldn't be read (or only partly).
    virtual void failed(const std::filesystem::path& /*path*/) {}
    /// False ends the search early (enough results).
    virtual bool wants_more() { return true; }
};

/// Searches everything below `root` (not `root` itself) for names `match` accepts. Hidden items,
/// and everything inside hidden folders, are skipped unless `include_hidden`. A linked `root` is
/// searched through its target; results keep the path that was asked for. Blocks; `stop` ends it
/// early. Returns true when the whole tree was searched, false when stopped or the listener had
/// enough. Throws std::runtime_error when `root` isn't a folder.
bool search(const std::filesystem::path& root, const Matcher& match, bool include_hidden, Listener& listener,
            const std::stop_token& stop = {});

}  // namespace fileem::file_search
