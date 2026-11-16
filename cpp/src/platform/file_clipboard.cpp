#include "platform/file_clipboard.h"

namespace fileem::platform {

void MemoryClipboard::set(const clipboard::Formats& formats) {
    const std::lock_guard lock(mutex_);
    formats_ = formats;
}

clipboard::Formats MemoryClipboard::get() {
    const std::lock_guard lock(mutex_);
    return formats_;
}

void MemoryClipboard::clear() {
    const std::lock_guard lock(mutex_);
    formats_.clear();
}

void FileClipboard::put(const std::vector<std::filesystem::path>& paths, bool cut) {
    backend_.set(clipboard::encode(paths, cut, os_));
    cut_files_ = cut ? paths : std::vector<std::filesystem::path>{};
}

void FileClipboard::put_text(const std::string& text) {
    clipboard::Formats formats;
    formats[clipboard::kText] = text;
    backend_.set(formats);
    cut_files_.clear();
}

std::optional<clipboard::ClipFiles> FileClipboard::read() {
    return clipboard::decode(backend_.get(), os_);
}

bool FileClipboard::has_files() {
    return read().has_value();
}

std::vector<std::filesystem::path> FileClipboard::files() {
    auto files = read();
    return files ? files->paths : std::vector<std::filesystem::path>{};
}

bool FileClipboard::is_cut() {
    if (cut_files_.empty()) {
        return false;
    }
    const auto files = read();
    return files && files->paths == cut_files_;
}

void FileClipboard::clear_after_move() {
    cut_files_.clear();
    backend_.clear();
}

}  // namespace fileem::platform
