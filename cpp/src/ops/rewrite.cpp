#include "ops/rewrite.h"

#include <atomic>
#include <cstdio>
#include <fstream>
#include <random>

#include "core/fs_util.h"
#include "ops/durable.h"
#include "ops/io_error.h"

namespace fs = std::filesystem;

namespace fileem::ops {

namespace {

std::atomic<void (*)(const fs::path&)> g_hook{nullptr};

fs::path temp_next_to(const fs::path& file) {
    std::random_device rd;
    const std::uint64_t r = (static_cast<std::uint64_t>(rd()) << 32) ^ rd();
    char hex[17];
    std::snprintf(hex, sizeof hex, "%016llx", static_cast<unsigned long long>(r));
    return file.parent_path() / fs_util::from_utf8(std::string(".fileem-") + hex + ".part");
}

void check(const std::error_code& ec) {
    if (ec) {
        throw IoError(ec);
    }
}

}  // namespace

void set_rewrite_hook_for_tests(void (*hook)(const fs::path&)) {
    g_hook.store(hook);
}

void rewrite_file(const fs::path& file, std::span<const std::uint8_t> bytes) {
    std::error_code ec;
    const fs::path real = fs::canonical(file, ec);  // a link's target changes, the link stays
    check(ec);
    const fs::file_status st = fs::status(real, ec);
    check(ec);
    if (!fs::is_regular_file(st)) {
        throw IoError("Not a file");
    }
    {
        // the file must be writable itself: a writable folder alone would let the rename replace a read-only file
        std::fstream probe(real, std::ios::in | std::ios::out | std::ios::binary);
        if (!probe) {
            throw_errc(std::errc::permission_denied);
        }
    }
    const fs::path temp = temp_next_to(real);
    try {
        {
            std::ofstream out(temp, std::ios::binary | std::ios::trunc);
            if (!out) {
                throw_last_error();
            }
            out.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
            out.close();
            if (!out) {
                throw IoError("The new contents could not be written");
            }
        }
        if (fs::file_size(temp, ec) != bytes.size() || ec) {
            throw IoError("The new contents could not be written completely");
        }
        durable::flush_file(temp);
        fs::permissions(temp, st.permissions(), fs::perm_options::replace, ec);
        check(ec);
        if (auto* hook = g_hook.load()) {
            hook(temp);
        }
        fs::rename(temp, real, ec);  // atomic replace (MoveFileExW with REPLACE_EXISTING on Windows)
        check(ec);
    } catch (...) {
        fs::remove(temp, ec);
        throw;
    }
}

}  // namespace fileem::ops
