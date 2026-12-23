#include "ops/zip_entries.h"

#include <algorithm>
#include <utility>

extern "C" {
#include "mz.h"
#include "mz_strm.h"
#include "mz_zip.h"
#include "mz_zip_rw.h"
}

#include "core/fs_util.h"
#include "core/text.h"

namespace fileem::ops::zip_entries {

namespace {

class Reader {
public:
    explicit Reader(const std::filesystem::path& zip) : handle_(mz_zip_reader_create()) {
        const std::string utf8 = fs_util::to_utf8(zip);
        open_ = handle_ != nullptr && fs_util::is_regular_file(zip) &&
                mz_zip_reader_open_file(handle_, utf8.c_str()) == MZ_OK;
    }
    ~Reader() {
        if (open_) {
            mz_zip_reader_close(handle_);
        }
        mz_zip_reader_delete(&handle_);
    }
    Reader(const Reader&) = delete;
    Reader& operator=(const Reader&) = delete;
    bool ok() const { return open_; }
    void* get() const { return handle_; }

private:
    void* handle_ = nullptr;
    bool open_ = false;
};

/// The bytes of the entry the reader stands at, at most `limit` of them.
std::optional<std::vector<std::uint8_t>> read_current(void* handle, std::size_t limit) {
    if (mz_zip_reader_entry_open(handle) != MZ_OK) {
        return std::nullopt;
    }
    std::vector<std::uint8_t> out;
    std::vector<std::uint8_t> buffer(1 << 16);
    for (;;) {
        const int32_t n = mz_zip_reader_entry_read(handle, buffer.data(), static_cast<int32_t>(buffer.size()));
        if (n < 0) {
            mz_zip_reader_entry_close(handle);
            return std::nullopt;  // damaged
        }
        if (n == 0) {
            break;
        }
        if (out.size() + static_cast<std::size_t>(n) > limit) {
            mz_zip_reader_entry_close(handle);
            return std::nullopt;  // bigger than we read, whatever the header says
        }
        out.insert(out.end(), buffer.begin(), buffer.begin() + n);
    }
    mz_zip_reader_entry_close(handle);
    return out;
}

}  // namespace

std::optional<std::vector<std::string>> names(const std::filesystem::path& zip, std::size_t max_entries) {
    Reader r(zip);
    if (!r.ok()) {
        return std::nullopt;
    }
    std::vector<std::string> out;
    for (int32_t rc = mz_zip_reader_goto_first_entry(r.get()); rc == MZ_OK && out.size() < max_entries;
         rc = mz_zip_reader_goto_next_entry(r.get())) {
        mz_zip_file* info = nullptr;
        if (mz_zip_reader_entry_get_info(r.get(), &info) != MZ_OK || info == nullptr || info->filename == nullptr) {
            continue;
        }
        if (mz_zip_reader_entry_is_dir(r.get()) != MZ_OK) {
            out.emplace_back(info->filename);
        }
    }
    return out;
}

std::optional<std::vector<std::uint8_t>> read(const std::filesystem::path& zip, const std::string& name,
                                              std::size_t limit) {
    Reader r(zip);
    if (!r.ok()) {
        return std::nullopt;
    }
    // ZIP names use '/'; OPC packages may start them with one
    std::string wanted = text::to_lower(name);
    while (!wanted.empty() && wanted.front() == '/') {
        wanted.erase(0, 1);
    }
    bool found = false;
    for (int32_t rc = mz_zip_reader_goto_first_entry(r.get()); rc == MZ_OK; rc = mz_zip_reader_goto_next_entry(r.get())) {
        mz_zip_file* info = nullptr;
        if (mz_zip_reader_entry_get_info(r.get(), &info) != MZ_OK || info == nullptr || info->filename == nullptr) {
            continue;
        }
        std::string entry = text::to_lower(info->filename);
        while (!entry.empty() && entry.front() == '/') {
            entry.erase(0, 1);
        }
        if (entry == wanted) {
            found = true;
            break;
        }
    }
    return found ? read_current(r.get(), limit) : std::nullopt;
}

std::optional<std::map<std::string, std::vector<std::uint8_t>>> read_all(
    const std::filesystem::path& zip, const std::function<bool(const std::string&)>& wanted, std::size_t limit,
    std::size_t total, const std::stop_token& stop) {
    Reader r(zip);
    if (!r.ok()) {
        return std::nullopt;
    }
    std::map<std::string, std::vector<std::uint8_t>> out;
    for (int32_t rc = mz_zip_reader_goto_first_entry(r.get()); rc == MZ_OK && !stop.stop_requested();
         rc = mz_zip_reader_goto_next_entry(r.get())) {
        mz_zip_file* info = nullptr;
        if (mz_zip_reader_entry_get_info(r.get(), &info) != MZ_OK || info == nullptr || info->filename == nullptr) {
            continue;
        }
        const std::string name = info->filename;
        if (mz_zip_reader_entry_is_dir(r.get()) == MZ_OK || !wanted(name) || out.contains(name)) {
            continue;
        }
        if (auto bytes = read_current(r.get(), std::min(limit, total))) {
            total -= bytes->size();
            out.emplace(name, std::move(*bytes));
        }
    }
    return out;
}

}  // namespace fileem::ops::zip_entries
