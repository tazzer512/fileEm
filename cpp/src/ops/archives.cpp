// ZIP compress and extract (minizip-ng). Archives are written to a temp file and renamed into place;
// extraction unpacks into a temp folder and renames it into place; entries that would land outside
// the target, have invalid names or grow past their declared size are skipped or stop the archive.

#include <algorithm>
#include <array>
#include <cctype>
#include <cstring>
#include <fstream>
#include <limits>

extern "C" {
#include "mz.h"
#include "mz_os.h"
#include "mz_strm.h"
#include "mz_zip.h"
#include "mz_zip_rw.h"
}

#include "core/fs_util.h"
#include "core/os.h"
#include "core/text.h"
#include "ops/operation_impl.h"

namespace fileem::ops {

namespace {

constexpr std::size_t kBuffer = 1 << 16;

std::string code_text(int32_t code) {
    return " (minizip error " + std::to_string(code) + ")";
}

class ZipReader {
public:
    ZipReader() : handle_(mz_zip_reader_create()) {}
    ~ZipReader() {
        if (open_) {
            mz_zip_reader_close(handle_);
        }
        mz_zip_reader_delete(&handle_);
    }
    ZipReader(const ZipReader&) = delete;
    ZipReader& operator=(const ZipReader&) = delete;

    /// MZ_OK or an error code.
    int32_t open(const fs::path& p) {
        const std::string utf8 = fs_util::to_utf8(p);
        const int32_t rc = mz_zip_reader_open_file(handle_, utf8.c_str());
        open_ = rc == MZ_OK;
        return rc;
    }
    void* get() const { return handle_; }

private:
    void* handle_ = nullptr;
    bool open_ = false;
};

class ZipWriter {
public:
    ZipWriter() : handle_(mz_zip_writer_create()) {
        mz_zip_writer_set_compress_method(handle_, MZ_COMPRESS_METHOD_DEFLATE);
        mz_zip_writer_set_compress_level(handle_, MZ_COMPRESS_LEVEL_DEFAULT);
    }
    ~ZipWriter() {
        close();
        mz_zip_writer_delete(&handle_);
    }
    ZipWriter(const ZipWriter&) = delete;
    ZipWriter& operator=(const ZipWriter&) = delete;

    int32_t open(const fs::path& p) {
        const std::string utf8 = fs_util::to_utf8(p);
        const int32_t rc = mz_zip_writer_open_file(handle_, utf8.c_str(), 0, 0);
        open_ = rc == MZ_OK;
        return rc;
    }
    int32_t close() {
        if (!open_) {
            return MZ_OK;
        }
        open_ = false;
        return mz_zip_writer_close(handle_);
    }
    void* get() const { return handle_; }

private:
    void* handle_ = nullptr;
    bool open_ = false;
};

// CP437 (the legacy ZIP name encoding) from 0x80 up.
constexpr std::array<char32_t, 128> kCp437 = {
    U'Ç', U'ü', U'é', U'â', U'ä', U'à', U'å', U'ç', U'ê', U'ë', U'è', U'ï', U'î', U'ì', U'Ä', U'Å', U'É', U'æ', U'Æ',
    U'ô', U'ö', U'ò', U'û', U'ù', U'ÿ', U'Ö', U'Ü', U'¢', U'£', U'¥', U'₧', U'ƒ', U'á', U'í', U'ó', U'ú', U'ñ', U'Ñ',
    U'ª', U'º', U'¿', U'⌐', U'¬', U'½', U'¼', U'¡', U'«', U'»', U'░', U'▒', U'▓', U'│', U'┤', U'╡', U'╢', U'╖', U'╕',
    U'╣', U'║', U'╗', U'╝', U'╜', U'╛', U'┐', U'└', U'┴', U'┬', U'├', U'─', U'┼', U'╞', U'╟', U'╚', U'╔', U'╩', U'╦',
    U'╠', U'═', U'╬', U'╧', U'╨', U'╤', U'╥', U'╙', U'╘', U'╒', U'╓', U'╫', U'╪', U'┘', U'┌', U'█', U'▄', U'▌', U'▐',
    U'▀', U'α', U'ß', U'Γ', U'π', U'Σ', U'σ', U'µ', U'τ', U'Φ', U'Θ', U'Ω', U'δ', U'∞', U'φ', U'ε', U'∩', U'≡', U'±',
    U'≥', U'≤', U'⌠', U'⌡', U'÷', U'≈', U'°', U'∙', U'·', U'√', U'ⁿ', U'²', U'■', U' '};

bool is_valid_utf8(std::string_view s) {
    std::size_t pos = 0;
    while (pos < s.size()) {
        if (text::next(s, pos) >= text::kRawByteBase) {
            return false;
        }
    }
    return true;
}

/// An entry name as UTF-8: names flagged UTF-8, or bytes that happen to be valid UTF-8, are taken as
/// they are; the rest is read as the legacy CP437.
std::string entry_name(const mz_zip_file& info) {
    // filename_size, not strlen: a name with a NUL inside must stay recognisable as invalid
    const std::string raw = info.filename != nullptr ? std::string(info.filename, info.filename_size) : std::string();
    if ((info.flag & MZ_ZIP_FLAG_UTF8) != 0 || is_valid_utf8(raw)) {
        return raw;
    }
    std::string out;
    for (const unsigned char c : raw) {
        text::append(out, c < 0x80 ? static_cast<char32_t>(c) : kCp437[c - 0x80]);
    }
    return out;
}

enum class NameCheck { Ok, Unsafe, Invalid, IsRoot };

/// Splits an entry name into the folder and file names below the extraction root. "\" counts as a
/// separator, "." parts are dropped and ".." parts go back up; a name that leaves the root, is
/// absolute or names a drive is Unsafe; one that is not a valid path (NUL, Windows rules) Invalid.
NameCheck check_entry_name(const std::string& name, std::vector<std::string>& parts) {
    if (name.find('\0') != std::string::npos) {
        return NameCheck::Invalid;
    }
    std::string n = name;
    std::replace(n.begin(), n.end(), '\\', '/');
    if (!n.empty() && n[0] == '/') {
        return NameCheck::Unsafe;
    }
    if (n.size() >= 2 && n[1] == ':' && std::isalpha(static_cast<unsigned char>(n[0])) != 0) {
        return NameCheck::Unsafe;  // "C:..." names a drive
    }
    std::size_t start = 0;
    while (start <= n.size()) {
        const auto slash = n.find('/', start);
        const std::string part = n.substr(start, slash == std::string::npos ? std::string::npos : slash - start);
        if (part.empty() || part == ".") {
            // nothing
        } else if (part == "..") {
            if (parts.empty()) {
                return NameCheck::Unsafe;
            }
            parts.pop_back();
        } else {
            if (os::is_windows() && fs_util::validate_name(part, true)) {
                return NameCheck::Invalid;
            }
            parts.push_back(part);
        }
        if (slash == std::string::npos) {
            break;
        }
        start = slash + 1;
    }
    return parts.empty() ? NameCheck::IsRoot : NameCheck::Ok;
}

}  // namespace

// ---- compress ----

void Impl::compress(const std::vector<fs::path>& work_list) {
    if (work_list.empty()) {
        return;
    }
    const fs::path out =
        fs_util::unique_name(target_dir / fs_util::from_utf8(FileOperation::archive_name(work_list)), false);
    const fs::path tmp = temp_sibling(out);
    bool placed = false;
    try {
        {
            ZipWriter writer;
            const int32_t rc = writer.open(tmp);
            if (rc != MZ_OK) {
                throw IoError("Cannot create the archive" + code_text(rc));
            }
            for (const auto& src : work_list) {
                add_to_zip(writer.get(), src, fs_util::to_utf8(src.filename()));
            }
            const int32_t closed = writer.close();
            if (closed != MZ_OK) {
                throw IoError("Cannot finish the archive" + code_text(closed));
            }
        }
        place(tmp, out, false);
        placed = true;
        const std::lock_guard lock(data_mu);
        result = out;
    } catch (...) {
        if (!placed) {
            delete_quietly(tmp);
        }
        throw;
    }
}

namespace {

constexpr std::uint32_t kUnixFile = 0100000;
constexpr std::uint32_t kUnixDirectory = 040000;

mz_zip_file make_info(const std::string& name, const sys::Attr& a, bool directory) {
    mz_zip_file info;
    std::memset(&info, 0, sizeof info);
    info.version_madeby = MZ_VERSION_MADEBY;
    info.compression_method = directory ? MZ_COMPRESS_METHOD_STORE : MZ_COMPRESS_METHOD_DEFLATE;
    info.filename = name.c_str();
    info.flag = MZ_ZIP_FLAG_UTF8;
    info.modified_date = static_cast<time_t>(a.mtime.sec);
    info.uncompressed_size = directory ? 0 : static_cast<int64_t>(a.size);
    const std::uint32_t mode = a.mode != 0 ? a.mode : (directory ? 0755u : 0644u);
    info.external_fa = ((directory ? kUnixDirectory : kUnixFile) | mode) << 16;
    info.external_fa |= directory ? 0x10u : 0x20u;  // the DOS directory / archive bits
    return info;
}

}  // namespace

void Impl::add_to_zip(void* writer, const fs::path& p, const std::string& entry_name_utf8) {
    check_cancel();
    const sys::Attr a = sys::stat_nofollow(p);
    if (a.is_symlink() || a.is_other() || (a.is_directory() && fs_util::is_junction(p))) {
        add_error(fs_util::to_utf8(p) + ": Links and special files are not added to archives");
        advance(0, 1);
        return;
    }
    set_message(fs_util::to_utf8(p));
    if (a.is_directory()) {
        const std::string name = entry_name_utf8 + "/";
        mz_zip_file info = make_info(name, a, true);
        int32_t rc = mz_zip_writer_entry_open(writer, &info);
        if (rc == MZ_OK) {
            rc = mz_zip_writer_entry_close(writer);
        }
        if (rc != MZ_OK) {
            throw IoError("Cannot write the archive" + code_text(rc));
        }
        advance(0, 1);
        std::vector<fs::path> children;
        try {
            children = sys::list_directory(p);
        } catch (const IoError& e) {
            error(p, e);
        }
        std::sort(children.begin(), children.end());
        for (const auto& child : children) {
            add_to_zip(writer, child, entry_name_utf8 + "/" + fs_util::to_utf8(child.filename()));
        }
        return;
    }
    // open before writing the entry header, so an unreadable file is skipped cleanly; a failure while
    // reading aborts the whole archive (the entry would be truncated)
    std::ifstream in(p, std::ios::binary);
    if (!in) {
        error(p, IoError(last_error()));
        advance(a.size, 1);
        return;
    }
    mz_zip_file info = make_info(entry_name_utf8, a, false);
    int32_t rc = mz_zip_writer_entry_open(writer, &info);
    if (rc != MZ_OK) {
        throw IoError("Cannot write the archive" + code_text(rc));
    }
    std::vector<char> buffer(kBuffer);
    for (;;) {
        in.read(buffer.data(), static_cast<std::streamsize>(buffer.size()));
        const auto n = static_cast<std::int32_t>(in.gcount());
        if (n <= 0) {
            break;
        }
        check_cancel();
        if (mz_zip_writer_entry_write(writer, buffer.data(), n) != n) {
            throw IoError("Cannot write the archive");
        }
        advance(static_cast<std::uint64_t>(n), 0);
    }
    if (in.bad()) {
        throw IoError("Cannot read " + fs_util::to_utf8(p));
    }
    rc = mz_zip_writer_entry_close(writer);
    if (rc != MZ_OK) {
        throw IoError("Cannot write the archive" + code_text(rc));
    }
    advance(0, 1);
}

// ---- extract ----

std::optional<ZipSize> Impl::zip_size(const fs::path& zip) {
    ZipReader reader;
    if (reader.open(zip) != MZ_OK) {
        return std::nullopt;
    }
    ZipSize size;
    int32_t rc = mz_zip_reader_goto_first_entry(reader.get());
    while (rc == MZ_OK) {
        check_cancel();
        mz_zip_file* info = nullptr;
        if (mz_zip_reader_entry_get_info(reader.get(), &info) != MZ_OK || info == nullptr) {
            break;
        }
        // a negative declared size (above 2^63 in the file) counts as too big: extract skips such entries,
        // but the free-space check must not take it as nothing
        const std::uint64_t declared = info->uncompressed_size < 0 ? std::numeric_limits<std::uint64_t>::max()
                                                                    : static_cast<std::uint64_t>(info->uncompressed_size);
        size.bytes = saturating_add(size.bytes, declared);
        size.entries++;
        rc = mz_zip_reader_goto_next_entry(reader.get());
    }
    return size;
}

/// Extracts into a hidden temp folder, then renames it into place: "name/" for archives with several
/// top-level entries (always for ExtractToFolder), or else the single top-level item itself. Entries
/// that would land outside the target (zip-slip) are refused.
void Impl::extract(const fs::path& zip) {
    std::string base = fs_util::display_name(zip);
    const auto dot = base.rfind('.');
    if (dot != std::string::npos && dot > 0) {
        base = base.substr(0, dot);
    }
    const fs::path tmp = temp_sibling(target_dir / fs_util::from_utf8(base));
    sys::create_directory(tmp);
    bool placed = false;
    try {
        const fs::path root = fs::absolute(tmp).lexically_normal();
        ZipReader reader;
        const int32_t opened = reader.open(zip);
        if (opened != MZ_OK) {
            throw IoError("Cannot read this archive" + code_text(opened));
        }
        const std::string zip_name = fs_util::to_utf8(zip);
        std::vector<char> buffer(kBuffer);
        for (int32_t rc = mz_zip_reader_goto_first_entry(reader.get()); rc == MZ_OK;
             rc = mz_zip_reader_goto_next_entry(reader.get())) {
            check_cancel();
            mz_zip_file* info = nullptr;
            if (mz_zip_reader_entry_get_info(reader.get(), &info) != MZ_OK || info == nullptr) {
                throw IoError("Cannot read this archive");
            }
            const std::string name = entry_name(*info);
            const std::int64_t declared = info->uncompressed_size;
            const std::int64_t mtime = static_cast<std::int64_t>(info->modified_date);
            const bool is_dir = mz_zip_reader_entry_is_dir(reader.get()) == MZ_OK ||
                                (!name.empty() && (name.back() == '/' || name.back() == '\\'));
            std::vector<std::string> parts;
            const NameCheck check = check_entry_name(name, parts);
            if (check == NameCheck::Invalid) {
                add_error(zip_name + ": Skipped entry with an invalid name \"" + name + "\"");
                advance(0, 1);
                continue;
            }
            if (check == NameCheck::Unsafe) {
                add_error(zip_name + ": Skipped unsafe entry \"" + name + "\"");
                advance(0, 1);
                continue;
            }
            if (check == NameCheck::IsRoot) {
                advance(0, 1);
                continue;
            }
            fs::path dest = root;
            for (const auto& part : parts) {
                dest /= fs_util::from_utf8(part);
            }
            set_message(name);
            std::error_code ec;
            if (is_dir) {
                fs::create_directories(dest, ec);
                if (ec) {
                    throw IoError(ec);
                }
                advance(0, 1);
                continue;
            }
            fs::create_directories(dest.parent_path(), ec);
            if (ec) {
                throw IoError(ec);
            }
            try {
                sys::create_file_exclusive(dest);
            } catch (const IoError& e) {
                if (!e.is(std::errc::file_exists)) {
                    throw;
                }
                add_error(zip_name + ": Duplicate entry \"" + name + "\" skipped");
                advance(0, 1);
                continue;
            }
            // Never write more than the size the archive declares for the entry: the free space check
            // trusts those sizes, and a crafted archive (zip bomb) could otherwise fill the disk.
            if (mz_zip_reader_entry_open(reader.get()) != MZ_OK) {
                throw IoError("Cannot open the entry \"" + name + "\" of this archive");
            }
            std::int64_t written = 0;
            {
                std::ofstream out(dest, std::ios::binary | std::ios::trunc);
                if (!out) {
                    mz_zip_reader_entry_close(reader.get());
                    throw IoError(last_error());
                }
                for (;;) {
                    const int32_t n =
                        mz_zip_reader_entry_read(reader.get(), buffer.data(), static_cast<int32_t>(buffer.size()));
                    if (n < 0) {
                        mz_zip_reader_entry_close(reader.get());
                        throw IoError("The entry \"" + name + "\" is damaged" + code_text(n));
                    }
                    if (n == 0) {
                        break;
                    }
                    check_cancel();
                    if (written + n > declared) {
                        mz_zip_reader_entry_close(reader.get());
                        throw IoError("Entry \"" + name + "\" is larger than the archive says; extraction stopped.");
                    }
                    out.write(buffer.data(), n);
                    written += n;
                    advance(static_cast<std::uint64_t>(n), 0);
                }
                out.flush();
                if (!out) {
                    mz_zip_reader_entry_close(reader.get());
                    throw IoError("Cannot write " + fs_util::to_utf8(dest));
                }
            }
            const int32_t closed = mz_zip_reader_entry_close(reader.get());
            if (closed != MZ_OK || written != declared) {
                throw IoError("The entry \"" + name + "\" is damaged" + code_text(closed));
            }
            if (mtime > 0) {
                sys::set_times(dest, sys::Stamp{mtime, 0}, sys::Stamp{mtime, 0});
            }
            advance(0, 1);
        }
        std::vector<fs::path> top = sys::list_directory(tmp);
        fs::path out;
        for (int attempt = 0;; ++attempt) {
            try {
                if (top.size() == 1 && kind == Kind::Extract) {
                    out = fs_util::unique_name(target_dir / top[0].filename(), false);
                    sys::rename_noreplace(top[0], out);
                    sys::remove_one(tmp);
                } else {
                    out = fs_util::unique_name(target_dir / fs_util::from_utf8(base), false);
                    sys::rename_noreplace(tmp, out);
                }
                break;
            } catch (const IoError& e) {
                if (!e.is(std::errc::file_exists) || attempt >= 5) {
                    throw;  // somebody created the name since we looked: look again
                }
            }
        }
        placed = true;
        const std::lock_guard lock(data_mu);
        result = out;
    } catch (...) {
        if (!placed) {
            delete_quietly(tmp);
        }
        throw;
    }
}

}  // namespace fileem::ops
