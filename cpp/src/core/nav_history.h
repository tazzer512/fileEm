#pragma once
// A tab's back / forward history (port of FileTab's history list): the visited folders, the
// position in them, at most 100 entries.

#include <cstddef>
#include <filesystem>
#include <vector>

namespace fileem {

class NavHistory {
public:
    static constexpr std::size_t kMax = 100;

    bool can_go_back() const { return index_ > 0; }
    bool can_go_forward() const { return index_ >= 0 && static_cast<std::size_t>(index_) + 1 < entries_.size(); }
    /// The folder one step back / forward; only valid when can_go_back() / can_go_forward().
    const std::filesystem::path& back_target() const { return entries_[static_cast<std::size_t>(index_ - 1)]; }
    const std::filesystem::path& forward_target() const { return entries_[static_cast<std::size_t>(index_ + 1)]; }

    /// A new folder was opened: forward entries are dropped; the same folder again changes nothing.
    void push(const std::filesystem::path& dir);
    /// A back / forward step completed: -1 or +1.
    void step(int by) { index_ += by; }

    std::size_t size() const { return entries_.size(); }

private:
    std::vector<std::filesystem::path> entries_;
    long index_ = -1;
};

}  // namespace fileem
