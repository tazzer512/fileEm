// ZIP compress and extract (minizip-ng); 7z and RAR extract (libarchive). Archives are written to a temp file and
// renamed into place; extraction unpacks into a temp folder and renames it into place; entries that would land outside
// the target, have invalid names or grow past their declared size are skipped or stop the archive.

#include <algorithm>
#include <array>
#include <atomic>
#include <cctype>
#include <cerrno>
#include <cstring>
#include <fstream>
#include <functional>
#include <limits>
#include <memory>

#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <archive.h>
#include <archive_entry.h>
#include <langinfo.h>
#include <locale.h>
#ifdef __APPLE__
#include <xlocale.h>
#endif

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
#include "ops/archive_formats.h"
#include "ops/archive_listing.h"
#include "ops/operation_impl.h"

namespace fileem::ops {

namespace {

constexpr std::size_t kBuffer = 1 << 16;
/// What libarchive gets of an archive at a time: a stop is noticed between two of these, also while it unpacks
/// everything stored before an entry of a solid archive in one call.
constexpr std::size_t kArchiveBlock = 1 << 15;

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
        if (!fs_util::is_regular_file(p)) {
            return MZ_OPEN_ERROR;  // opening a pipe would wait for its writer forever
        }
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
    if (a.is_symlink() || a.is_other()) {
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

namespace {

/// libarchive converts entry names through the thread's character set (no iconv here): in the "C" locale every 7z
/// name fails to convert and comes back empty. An app started from the macOS Finder, or anywhere LANG is unset, runs
/// in "C". So while libarchive reads, the job's thread uses a UTF-8 character set of its own (uselocale, this thread
/// only); Windows keeps names as wide strings and needs none.
class Utf8Names {
public:
    Utf8Names() {
        const char* codeset = nl_langinfo(CODESET);
        if (codeset != nullptr && (std::strcmp(codeset, "UTF-8") == 0 || std::strcmp(codeset, "utf8") == 0)) {
            return;
        }
        for (const char* name : {"C.UTF-8", "C.utf8", "en_US.UTF-8", "UTF-8"}) {
            locale_ = newlocale(LC_CTYPE_MASK, name, static_cast<locale_t>(nullptr));
            if (locale_ != static_cast<locale_t>(nullptr)) {
                previous_ = uselocale(locale_);
                return;
            }
        }
    }
    ~Utf8Names() {
        if (locale_ != static_cast<locale_t>(nullptr)) {
            uselocale(previous_);
            freelocale(locale_);
        }
    }
    Utf8Names(const Utf8Names&) = delete;
    Utf8Names& operator=(const Utf8Names&) = delete;

private:
    locale_t locale_ = static_cast<locale_t>(nullptr);
    locale_t previous_ = static_cast<locale_t>(nullptr);
};

/// libarchive's reader for 7z and RAR (4 and 5): only those formats, no filters (a smaller attack surface).
///
/// The files are read through our own callbacks, not libarchive's: one call into libarchive can unpack gigabytes (the
/// first data of an entry in a solid 7z unpacks everything before it), and only the callback can end that. `stopped` is
/// asked before each block; true makes the call fail, and the caller then says that it was stopped.
class LaReader {
public:
    using Stopped = std::function<bool()>;

    /// `tar`: tar instead (the preview's listing only; Extract doesn't take tar), compressed by gzip, bzip2 or xz.
    explicit LaReader(Stopped stopped, bool tar = false, std::atomic<std::uint64_t>* bytes_read = nullptr)
        : handle_(archive_read_new()), stopped_(std::move(stopped)), bytes_read_(bytes_read) {
        if (tar) {
            archive_read_support_format_tar(handle_);
            archive_read_support_filter_gzip(handle_);
            archive_read_support_filter_bzip2(handle_);
            archive_read_support_filter_xz(handle_);
            return;
        }
        archive_read_support_format_7zip(handle_);
        archive_read_support_format_rar(handle_);
        archive_read_support_format_rar5(handle_);
    }
    ~LaReader() { archive_read_free(handle_); }
    LaReader(const LaReader&) = delete;
    LaReader& operator=(const LaReader&) = delete;

    /// ARCHIVE_OK or an error; several volumes are read as one archive, in order.
    int open(const std::vector<fs::path>& volumes) {
        for (const fs::path& v : volumes) {
            volumes_.push_back(std::make_unique<Volume>(*this, v));
            if (archive_read_append_callback_data(handle_, volumes_.back().get()) != ARCHIVE_OK) {
                return ARCHIVE_FATAL;
            }
        }
        archive_read_set_open_callback(handle_, [](archive* a, void* v) { return static_cast<Volume*>(v)->open(a); });
        archive_read_set_read_callback(
            handle_, [](archive* a, void* v, const void** block) { return static_cast<Volume*>(v)->read(a, block); });
        archive_read_set_skip_callback(
            handle_, [](archive*, void* v, la_int64_t count) { return static_cast<Volume*>(v)->skip(count); });
        archive_read_set_seek_callback(handle_, [](archive* a, void* v, la_int64_t offset, int whence) {
            return static_cast<Volume*>(v)->seek(a, offset, whence);
        });
        archive_read_set_switch_callback(handle_, [](archive* a, void* from, void* to) {
            static_cast<Volume*>(from)->close();
            return static_cast<Volume*>(to)->open(a);
        });
        archive_read_set_close_callback(handle_, [](archive*, void* v) {
            static_cast<Volume*>(v)->close();
            return ARCHIVE_OK;
        });
        return archive_read_open1(handle_);
    }
    archive* get() const { return handle_; }
    std::string error() const {
        const char* e = archive_error_string(handle_);
        return e != nullptr && *e != '\0' ? std::string(e) : std::string("unknown error");
    }

private:
    /// One file of the archive. Nothing here throws: libarchive's C code is the caller.
    class Volume {
    public:
        Volume(LaReader& reader, fs::path path) : reader_(reader), path_(std::move(path)), buffer_(kArchiveBlock) {}
        ~Volume() { close(); }
        Volume(const Volume&) = delete;
        Volume& operator=(const Volume&) = delete;

        int open(archive* a) {
            close();
            // O_NONBLOCK: a pipe with the name of an archive would keep open() waiting for its writer forever
            fd_ = ::open(path_.c_str(), O_RDONLY | O_CLOEXEC | O_NONBLOCK);
            struct stat st {};
            if (fd_ < 0 || ::fstat(fd_, &st) != 0) {
                archive_set_error(a, errno, "%s", std::strerror(errno));
                close();
                return ARCHIVE_FATAL;
            }
            if (!S_ISREG(st.st_mode)) {
                archive_set_error(a, EINVAL, "it is not a regular file");
                close();
                return ARCHIVE_FATAL;
            }
            size_ = static_cast<la_int64_t>(st.st_size);
            at_ = 0;
            return ARCHIVE_OK;
        }
        void close() {
            if (fd_ >= 0) {
                ::close(fd_);
                fd_ = -1;
            }
        }
        la_ssize_t read(archive* a, const void** block) {
            *block = buffer_.data();
            if (reader_.stopped_ && reader_.stopped_()) {
                archive_set_error(a, ECANCELED, "stopped");
                return ARCHIVE_FATAL;
            }
            for (;;) {
                const ssize_t n = ::pread(fd_, buffer_.data(), buffer_.size(), static_cast<off_t>(at_));
                if (n >= 0) {
                    at_ += n;
                    if (reader_.bytes_read_ != nullptr) {
                        *reader_.bytes_read_ += static_cast<std::uint64_t>(n);
                    }
                    return static_cast<la_ssize_t>(n);
                }
                if (errno != EINTR) {
                    archive_set_error(a, errno, "%s", std::strerror(errno));
                    return ARCHIVE_FATAL;
                }
            }
        }
        /// How far it went: never past the end, so an archive that is cut off still reads as cut off.
        la_int64_t skip(la_int64_t count) {
            const la_int64_t went = std::clamp<la_int64_t>(count, 0, std::max<la_int64_t>(0, size_ - at_));
            at_ += went;
            return went;
        }
        la_int64_t seek(archive* a, la_int64_t offset, int whence) {
            const la_int64_t base = whence == SEEK_SET ? 0 : whence == SEEK_CUR ? at_ : size_;
            la_int64_t to = 0;
            if (__builtin_add_overflow(base, offset, &to) || to < 0) {
                archive_set_error(a, EINVAL, "a place before the start of the file");
                return ARCHIVE_FATAL;
            }
            at_ = to;
            return at_;
        }

    private:
        LaReader& reader_;
        fs::path path_;
        std::vector<char> buffer_;
        int fd_ = -1;
        la_int64_t size_ = 0;
        la_int64_t at_ = 0;
    };

    archive* handle_;
    Stopped stopped_;
    std::atomic<std::uint64_t>* bytes_read_;
    std::vector<std::unique_ptr<Volume>> volumes_;  // freed after handle_, which calls them until it is freed
};

const char* const kEncrypted = "This archive is encrypted: fileEm can't extract password-protected archives.";

/// Why reading `r` failed, for people: an encrypted archive says so.
std::string read_failure(const LaReader& r) {
    // only once a format was recognised: when none was, libarchive leaves its format pointer past the end of its
    // table, and asking about encryption would read through it (a crash on a file that only looks like an archive)
    if (archive_format(r.get()) != 0 && archive_read_has_encrypted_entries(r.get()) > 0) {
        return kEncrypted;
    }
    return "Cannot read this archive: " + r.error();
}

/// An entry's name as UTF-8: libarchive's conversion (7z and RAR 5 store Unicode names), else the stored bytes, taken
/// as they are when they are valid UTF-8 and as the legacy CP437 otherwise (old RAR files from DOS and Windows).
std::string la_name(archive_entry* e, bool hardlink) {
    if (const char* utf8 = hardlink ? archive_entry_hardlink_utf8(e) : archive_entry_pathname_utf8(e)) {
        return utf8;
    }
    const char* raw = hardlink ? archive_entry_hardlink(e) : archive_entry_pathname(e);
    if (raw == nullptr) {
        return {};
    }
    const std::string bytes(raw);
    if (is_valid_utf8(bytes)) {
        return bytes;
    }
    std::string out;
    for (const unsigned char c : bytes) {
        text::append(out, c < 0x80 ? static_cast<char32_t>(c) : kCp437[c - 0x80]);
    }
    return out;
}

}  // namespace

std::optional<ArchiveSize> Impl::archive_size(const fs::path& archive) {
    using archive_formats::Format;
    if (archive_formats::of(archive) == Format::Zip) {
        return zip_size(archive);
    }
    [[maybe_unused]] const Utf8Names names;  // empty on Windows (wide names)
    LaReader reader([this] { return stop_asked(); });
    if (reader.open(archive_formats::volumes(archive, [](const fs::path& p) { return sys::exists_nofollow(p); })) !=
        ARCHIVE_OK) {
        check_cancel();
        return std::nullopt;
    }
    ArchiveSize size;
    archive_entry* e = nullptr;
    // the headers only: what isn't read is skipped (a declared size not set counts as nothing; extract refuses it).
    // ARCHIVE_EOF is positive: only OK and WARN are entries
    for (int r = archive_read_next_header(reader.get(), &e); r == ARCHIVE_OK || r == ARCHIVE_WARN;
         r = archive_read_next_header(reader.get(), &e)) {
        check_cancel();
        if (!is_chosen(la_name(e, false))) {
            continue;
        }
        if (archive_entry_size_is_set(e) != 0) {
            const la_int64_t declared = archive_entry_size(e);
            size.bytes = saturating_add(size.bytes, declared < 0 ? std::numeric_limits<std::uint64_t>::max()
                                                                 : static_cast<std::uint64_t>(declared));
        }
        size.entries++;
    }
    check_cancel();  // a stop ends the reading like damage does
    return size;
}

/// Whether to end a long call into libarchive. Waits while the operation is paused; never throws (C code calls it).
bool Impl::stop_asked() noexcept {
    try {
        check_cancel();
        return false;
    } catch (...) {
        return true;
    }
}

std::optional<ArchiveSize> Impl::zip_size(const fs::path& zip) {
    ZipReader reader;
    if (reader.open(zip) != MZ_OK) {
        return std::nullopt;
    }
    ArchiveSize size;
    int32_t rc = mz_zip_reader_goto_first_entry(reader.get());
    while (rc == MZ_OK) {
        check_cancel();
        mz_zip_file* info = nullptr;
        if (mz_zip_reader_entry_get_info(reader.get(), &info) != MZ_OK || info == nullptr) {
            break;
        }
        if (!is_chosen(entry_name(*info))) {
            rc = mz_zip_reader_goto_next_entry(reader.get());
            continue;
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

namespace {

/// A name's parts as written ("\\" a separator, empty and "." parts dropped, ".." kept as it is).
std::vector<std::string> plain_parts(const std::string& name) {
    std::vector<std::string> out;
    std::string piece;
    for (const char c : name) {
        if (c == '/' || c == '\\') {
            if (!piece.empty() && piece != ".") {
                out.push_back(piece);
            }
            piece.clear();
        } else {
            piece += c;
        }
    }
    if (!piece.empty() && piece != ".") {
        out.push_back(piece);
    }
    return out;
}

bool starts_with(const std::vector<std::string>& parts, const std::vector<std::string>& prefix) {
    return parts.size() >= prefix.size() && std::equal(prefix.begin(), prefix.end(), parts.begin());
}

}  // namespace

std::optional<std::size_t> Impl::chosen_depth(const std::vector<std::string>& parts) {
    if (archive_entries.empty()) {
        return 0;
    }
    if (!chosen_made) {
        chosen_made = true;
        for (const std::string& e : archive_entries) {
            std::vector<std::string> c;
            if (check_entry_name(e, c) == NameCheck::Ok) {
                chosen.push_back(std::move(c));
            }
        }
    }
    // the outermost chosen item that holds the entry: a file chosen with its folder lands once, in the folder
    std::optional<std::size_t> depth;
    for (const auto& c : chosen) {
        if (starts_with(parts, c) && (!depth || c.size() - 1 < *depth)) {
            depth = c.size() - 1;
        }
    }
    return depth;
}

bool Impl::is_chosen(const std::string& name) {
    if (archive_entries.empty()) {
        return true;
    }
    std::vector<std::string> parts;
    const NameCheck check = check_entry_name(name, parts);
    if (check == NameCheck::Ok) {
        return chosen_depth(parts).has_value();
    }
    if (check == NameCheck::IsRoot) {
        return false;
    }
    // unsafe or invalid: chosen when its plain parts lie in a chosen item, so that prepare_entry reports it
    const auto plain = plain_parts(name);
    chosen_depth({});  // makes the chosen parts
    return std::any_of(chosen.begin(), chosen.end(), [&plain](const auto& c) { return starts_with(plain, c); });
}

/// Where entry `name` goes below `root`, checked: nullopt when it was skipped (and reported) or was a folder (made).
/// A file's path is created empty and exclusively: a second entry with the same name is skipped, never merged.
std::optional<fs::path> Impl::prepare_entry(const fs::path& root, const std::string& archive_name,
                                            const std::string& name, bool is_dir) {
    std::vector<std::string> parts;
    const NameCheck check = check_entry_name(name, parts);
    if (check == NameCheck::Invalid) {
        add_error(archive_name + ": Skipped entry with an invalid name \"" + name + "\"");
        advance(0, 1);
        return std::nullopt;
    }
    if (check == NameCheck::Unsafe) {
        add_error(archive_name + ": Skipped unsafe entry \"" + name + "\"");
        advance(0, 1);
        return std::nullopt;
    }
    if (check == NameCheck::IsRoot) {
        advance(0, 1);
        return std::nullopt;
    }
    // chosen entries land as themselves: the folders above them in the archive are left out
    const auto depth = chosen_depth(parts);
    if (!depth) {
        advance(0, 1);  // "a/../b": named inside a chosen folder, but it isn't there
        return std::nullopt;
    }
    parts.erase(parts.begin(), parts.begin() + static_cast<std::ptrdiff_t>(*depth));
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
        return std::nullopt;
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
        add_error(archive_name + ": Duplicate entry \"" + name + "\" skipped");
        advance(0, 1);
        return std::nullopt;
    }
    return dest;
}

/// Writes an entry's data to `dest` from `read` (bytes read into the buffer, 0 at the end; it throws on damage) and
/// returns how much was written. Never more than `declared`: the free space check trusts the archive's sizes, and a
/// crafted archive (zip bomb) could otherwise fill the disk.
std::int64_t Impl::write_entry(const fs::path& dest, const std::string& name, std::int64_t declared,
                               const std::function<std::int64_t(char*, std::size_t)>& read) {
    std::vector<char> buffer(kBuffer);
    std::int64_t written = 0;
    std::ofstream out(dest, std::ios::binary | std::ios::trunc);
    if (!out) {
        throw IoError(last_error());
    }
    for (;;) {
        const std::int64_t n = read(buffer.data(), buffer.size());
        if (n == 0) {
            break;
        }
        check_cancel();
        if (written + n > declared) {
            throw IoError("Entry \"" + name + "\" is larger than the archive says; extraction stopped.");
        }
        out.write(buffer.data(), static_cast<std::streamsize>(n));
        written += n;
        advance(static_cast<std::uint64_t>(n), 0);
    }
    out.flush();
    if (!out) {
        throw IoError("Cannot write " + fs_util::to_utf8(dest));
    }
    return written;
}

namespace {

/// Keeps an extracted program runnable: when the archive's Unix mode for the entry has an x bit, `dest`
/// gets x wherever it has r (its read bits came from the umask). Never setuid, setgid or sticky, never more than read
/// allows; a file system without these bits (FAT) just keeps the file as it is.
void keep_executable(const fs::path& dest, std::uint32_t archived_mode) {
    if ((archived_mode & 0111u) == 0) {
        return;
    }
    std::error_code ec;
    const fs::perms now = fs::symlink_status(dest, ec).permissions();
    if (ec) {
        return;
    }
    const auto bits = static_cast<unsigned>(now) & 0777u;
    const auto wanted = bits | ((bits & 0444u) >> 2);
    if (wanted != bits) {
        fs::permissions(dest, static_cast<fs::perms>(wanted), fs::perm_options::replace | fs::perm_options::nofollow,
                        ec);
    }
}

/// The Unix mode a ZIP entry carries (in the high half of its external attributes), or 0 when it was not made on Unix.
std::uint32_t zip_unix_mode(const mz_zip_file& info) {
    // "version made by" host: Unix (also Info-ZIP and Finder on macOS) or macOS (minizip-ng's own on a Mac)
    const int host = info.version_madeby >> 8;
    return host == MZ_HOST_SYSTEM_UNIX || host == MZ_HOST_SYSTEM_OSX_DARWIN ? (info.external_fa >> 16) & 07777u : 0;
}

}  // namespace

void Impl::unpack_zip(const fs::path& zip, const fs::path& root) {
    ZipReader reader;
    const int32_t opened = reader.open(zip);
    if (opened != MZ_OK) {
        throw IoError("Cannot read this archive" + code_text(opened));
    }
    const std::string zip_name = fs_util::to_utf8(zip);
    for (int32_t rc = mz_zip_reader_goto_first_entry(reader.get()); rc == MZ_OK;
         rc = mz_zip_reader_goto_next_entry(reader.get())) {
        check_cancel();
        mz_zip_file* info = nullptr;
        if (mz_zip_reader_entry_get_info(reader.get(), &info) != MZ_OK || info == nullptr) {
            throw IoError("Cannot read this archive");
        }
        const std::string name = entry_name(*info);
        if (!is_chosen(name)) {
            continue;
        }
        const std::int64_t declared = info->uncompressed_size;
        const std::int64_t mtime = static_cast<std::int64_t>(info->modified_date);
        const bool is_dir = mz_zip_reader_entry_is_dir(reader.get()) == MZ_OK ||
                            (!name.empty() && (name.back() == '/' || name.back() == '\\'));
        const auto dest = prepare_entry(root, zip_name, name, is_dir);
        if (!dest) {
            continue;
        }
        if (mz_zip_reader_entry_open(reader.get()) != MZ_OK) {
            throw IoError("Cannot open the entry \"" + name + "\" of this archive");
        }
        std::int64_t written = 0;
        try {
            written = write_entry(*dest, name, declared, [&](char* buffer, std::size_t size) -> std::int64_t {
                const int32_t n = mz_zip_reader_entry_read(reader.get(), buffer, static_cast<int32_t>(size));
                if (n < 0) {
                    throw IoError("The entry \"" + name + "\" is damaged" + code_text(n));
                }
                return n;
            });
        } catch (...) {
            mz_zip_reader_entry_close(reader.get());
            throw;
        }
        const int32_t closed = mz_zip_reader_entry_close(reader.get());
        if (closed != MZ_OK || written != declared) {
            throw IoError("The entry \"" + name + "\" is damaged" + code_text(closed));
        }
        keep_executable(*dest, zip_unix_mode(*info));
        if (mtime > 0) {
            sys::set_times(*dest, sys::Stamp{mtime, 0}, sys::Stamp{mtime, 0});
        }
        advance(0, 1);
    }
}

void Impl::unpack_libarchive(const std::vector<fs::path>& volumes, const fs::path& root,
                             const std::string& archive_name) {
    [[maybe_unused]] const Utf8Names names;  // empty on Windows (wide names)
    LaReader reader([this] { return stop_asked(); });
    if (reader.open(volumes) != ARCHIVE_OK) {
        check_cancel();  // stopped, not damaged
        throw IoError(read_failure(reader));
    }
    for (;;) {
        check_cancel();
        archive_entry* e = nullptr;
        const int header = archive_read_next_header(reader.get(), &e);
        if (header == ARCHIVE_EOF) {
            break;
        }
        if (header < ARCHIVE_WARN) {
            check_cancel();
            throw IoError(read_failure(reader));
        }
        if (archive_entry_is_encrypted(e) != 0) {
            throw IoError(kEncrypted);  // nothing half-extracted: the temp folder goes
        }
        const std::string name = la_name(e, false);
        if (!is_chosen(name)) {
            continue;  // its data is skipped with the next header
        }
        if (name.empty()) {
            add_error(archive_name + ": Skipped an entry whose name can't be read");
            advance(0, 1);
            continue;
        }
        const auto type = archive_entry_filetype(e);
        const bool hardlink = archive_entry_hardlink(e) != nullptr;
        // links are left out, as Compress leaves them out: one could point anywhere, and a later entry written
        // through it would land outside the target
        if (type == AE_IFLNK || archive_entry_symlink(e) != nullptr) {
            add_error(archive_name + ": Skipped link \"" + name + "\"");
            advance(0, 1);
            continue;
        }
        if (!hardlink && type != AE_IFREG && type != AE_IFDIR) {
            add_error(archive_name + ": Skipped special file \"" + name + "\"");
            advance(0, 1);
            continue;
        }
        const bool is_dir = !hardlink && type == AE_IFDIR;
        if (!is_dir && !hardlink && archive_entry_size_is_set(e) == 0) {
            add_error(archive_name + ": Skipped entry of unknown size \"" + name + "\"");
            advance(0, 1);
            continue;
        }
        const auto dest = prepare_entry(root, archive_name, name, is_dir);
        if (!dest) {
            continue;
        }
        if (hardlink) {
            // a second name for a file extracted before it: a copy of that file (never a link to it)
            const std::string target = la_name(e, true);
            std::vector<std::string> parts;
            fs::path from = root;
            bool found = check_entry_name(target, parts) == NameCheck::Ok;
            // its file was extracted where the choice put it (or not at all)
            if (const auto depth = found ? chosen_depth(parts) : std::nullopt) {
                parts.erase(parts.begin(), parts.begin() + static_cast<std::ptrdiff_t>(*depth));
            } else {
                found = false;
            }
            for (const auto& part : parts) {
                from /= fs_util::from_utf8(part);
            }
            try {
                found = found && sys::stat_nofollow(from).is_regular();
            } catch (const IoError&) {
                found = false;
            }
            if (found) {
                std::error_code ec;
                fs::copy_file(from, *dest, fs::copy_options::overwrite_existing, ec);
                if (ec) {
                    throw IoError(ec);
                }
            } else {
                delete_quietly(*dest);
                add_error(archive_name + ": Skipped hard link \"" + name + "\" (its file \"" + target +
                          "\" is not in the archive before it)");
            }
            advance(0, 1);
            continue;
        }
        const std::int64_t declared = archive_entry_size(e);
        const std::int64_t written = write_entry(*dest, name, declared, [&](char* buffer, std::size_t size) {
            const la_ssize_t n = archive_read_data(reader.get(), buffer, size);
            if (n < 0) {
                check_cancel();
                if (archive_read_has_encrypted_entries(reader.get()) > 0) {
                    throw IoError(kEncrypted);
                }
                throw IoError("The entry \"" + name + "\" is damaged: " + reader.error());
            }
            return static_cast<std::int64_t>(n);
        });
        if (written != declared) {
            throw IoError("The entry \"" + name + "\" is damaged: it ends early");
        }
        keep_executable(*dest, static_cast<std::uint32_t>(archive_entry_perm(e)));
        if (archive_entry_mtime_is_set(e) != 0 && archive_entry_mtime(e) > 0) {
            const sys::Stamp when{static_cast<std::int64_t>(archive_entry_mtime(e)),
                                  static_cast<std::int64_t>(archive_entry_mtime_nsec(e))};
            sys::set_times(*dest, when, when);
        }
        advance(0, 1);
    }
}

/// Extracts into a hidden temp folder, then renames it into place: "name/" for archives with several
/// top-level entries (always for ExtractToFolder), or else the single top-level item itself. Entries
/// that would land outside the target (zip-slip) are refused.
void Impl::extract(const fs::path& archive) {
    using archive_formats::Format;
    const std::string base = archive_formats::base_name(archive);
    const fs::path tmp = temp_sibling(target_dir / fs_util::from_utf8(base));
    sys::create_directory(tmp);
    bool placed = false;
    try {
        const fs::path root = fs::absolute(tmp).lexically_normal();
        if (archive_formats::of(archive) == Format::SevenZip || archive_formats::of(archive) == Format::Rar) {
            unpack_libarchive(
                archive_formats::volumes(archive, [](const fs::path& p) { return sys::exists_nofollow(p); }), root,
                fs_util::to_utf8(archive));
        } else {
            unpack_zip(archive, root);
        }
        std::vector<fs::path> top = sys::list_directory(tmp);
        if (!archive_entries.empty() && kind == Kind::Extract) {
            // chosen entries: each item lands in the target as itself
            if (top.empty()) {
                throw IoError("The chosen entries are not in this archive");
            }
            std::optional<fs::path> first;
            for (const fs::path& item : top) {
                fs::path out;
                for (int attempt = 0;; ++attempt) {
                    try {
                        out = fs_util::unique_name(target_dir / item.filename(), false);
                        sys::rename_noreplace(item, out);
                        break;
                    } catch (const IoError& e) {
                        if (!e.is(std::errc::file_exists) || attempt >= 5) {
                            throw;
                        }
                    }
                }
                if (!first) {
                    first = out;
                }
            }
            sys::remove_one(tmp);
            placed = true;
            const std::lock_guard lock(data_mu);
            result = first;
            return;
        }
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

// ---- the preview's listing ----

namespace archive_listing {

namespace {

bool is_tar(std::string_view lower_name) {
    for (const std::string_view ext : {".tar", ".tgz", ".tbz", ".tbz2", ".txz", ".tar.gz", ".tar.bz2", ".tar.xz"}) {
        if (lower_name.ends_with(ext)) {
            return true;
        }
    }
    return false;
}

std::optional<FileTime> from_seconds(std::int64_t seconds) {
    if (seconds <= 0) {
        return std::nullopt;
    }
    return FileTime(std::chrono::seconds(seconds));
}

archive_tree::Listing list_zip(const fs::path& zip, std::size_t max_entries, const std::stop_token& stop) {
    ZipReader reader;
    const int32_t opened = reader.open(zip);
    if (opened != MZ_OK) {
        throw std::runtime_error("Cannot read this archive" + code_text(opened));
    }
    archive_tree::Listing out;
    out.format = "ZIP";
    for (int32_t rc = mz_zip_reader_goto_first_entry(reader.get()); rc == MZ_OK;
         rc = mz_zip_reader_goto_next_entry(reader.get())) {
        if (stop.stop_requested()) {
            out.truncated = true;
            break;
        }
        if (out.items.size() >= max_entries) {
            out.truncated = true;
            break;
        }
        mz_zip_file* info = nullptr;
        if (mz_zip_reader_entry_get_info(reader.get(), &info) != MZ_OK || info == nullptr) {
            throw std::runtime_error("Cannot read this archive");
        }
        archive_tree::Item item;
        item.path = entry_name(*info);
        item.directory = mz_zip_reader_entry_is_dir(reader.get()) == MZ_OK ||
                         (!item.path.empty() && (item.path.back() == '/' || item.path.back() == '\\'));
        if (!item.directory && info->uncompressed_size >= 0) {
            item.size = info->uncompressed_size;
        }
        item.modified = from_seconds(static_cast<std::int64_t>(info->modified_date));
        item.link = mz_zip_attrib_is_symlink(info->external_fa, info->version_madeby) == MZ_OK;
        item.encrypted = (info->flag & MZ_ZIP_FLAG_ENCRYPTED) != 0;
        out.items.push_back(std::move(item));
    }
    return out;
}

archive_tree::Listing list_libarchive(const std::vector<fs::path>& volumes, bool tar, std::size_t max_entries,
                                      const std::stop_token& stop) {
    [[maybe_unused]] const Utf8Names names;
    LaReader reader([&stop] { return stop.stop_requested(); }, tar);
    if (reader.open(volumes) != ARCHIVE_OK) {
        throw std::runtime_error(read_failure(reader));
    }
    archive_tree::Listing out;
    for (;;) {
        if (stop.stop_requested() || out.items.size() >= max_entries) {
            out.truncated = true;
            break;
        }
        archive_entry* e = nullptr;
        const int header = archive_read_next_header(reader.get(), &e);
        if (header == ARCHIVE_EOF) {
            break;
        }
        if (header < ARCHIVE_WARN) {
            if (out.items.empty()) {
                throw std::runtime_error(read_failure(reader));
            }
            out.truncated = true;  // damaged further on: what was read is still shown
            break;
        }
        if (out.format.empty()) {
            const int code = archive_format(reader.get());
            out.format = (code & ARCHIVE_FORMAT_BASE_MASK) == ARCHIVE_FORMAT_7ZIP ? "7z"
                         : (code & ARCHIVE_FORMAT_BASE_MASK) == ARCHIVE_FORMAT_RAR   ? "RAR"
                         : (code & ARCHIVE_FORMAT_BASE_MASK) == ARCHIVE_FORMAT_RAR_V5 ? "RAR"
                                                                                       : "tar";
        }
        archive_tree::Item item;
        item.path = la_name(e, false);
        const auto type = archive_entry_filetype(e);
        item.directory = type == AE_IFDIR;
        item.link = type == AE_IFLNK || archive_entry_symlink(e) != nullptr;
        if (!item.directory && archive_entry_size_is_set(e) != 0) {
            item.size = archive_entry_size(e);
        }
        if (archive_entry_mtime_is_set(e) != 0) {
            item.modified = from_seconds(archive_entry_mtime(e));
        }
        item.encrypted = archive_entry_is_encrypted(e) != 0;
        if (!item.path.empty()) {
            out.items.push_back(std::move(item));
        }
        // headers only: the data is skipped (cheap, except in a solid 7z block)
    }
    if (out.format.empty()) {
        out.format = tar ? "tar" : archive_formats::of(volumes.front()) == archive_formats::Format::SevenZip ? "7z" : "RAR";
    }
    return out;
}

/// Reads up to `limit` bytes through `read` (bytes into the buffer, 0 at the end, negative on damage); nullopt past
/// `limit`.
std::optional<std::vector<std::uint8_t>> read_bounded(std::size_t limit, const std::stop_token& stop,
                                                      const std::function<std::int64_t(char*, std::size_t)>& read) {
    std::vector<std::uint8_t> out;
    std::vector<char> buffer(kBuffer);
    for (;;) {
        if (stop.stop_requested()) {
            throw std::runtime_error("stopped");
        }
        const std::int64_t n = read(buffer.data(), buffer.size());
        if (n == 0) {
            return out;
        }
        if (out.size() + static_cast<std::size_t>(n) > limit) {
            return std::nullopt;  // never more than the limit, whatever the header said
        }
        out.insert(out.end(), buffer.data(), buffer.data() + n);
    }
}

std::optional<std::vector<std::uint8_t>> read_zip_entry(const fs::path& zip, const std::string& entry,
                                                        std::size_t limit, const std::stop_token& stop) {
    ZipReader reader;
    const int32_t opened = reader.open(zip);
    if (opened != MZ_OK) {
        throw std::runtime_error("Cannot read this archive" + code_text(opened));
    }
    for (int32_t rc = mz_zip_reader_goto_first_entry(reader.get()); rc == MZ_OK;
         rc = mz_zip_reader_goto_next_entry(reader.get())) {
        if (stop.stop_requested()) {
            throw std::runtime_error("stopped");
        }
        mz_zip_file* info = nullptr;
        if (mz_zip_reader_entry_get_info(reader.get(), &info) != MZ_OK || info == nullptr) {
            throw std::runtime_error("Cannot read this archive");
        }
        if (entry_name(*info) != entry) {
            continue;
        }
        if (mz_zip_reader_entry_is_dir(reader.get()) == MZ_OK) {
            throw std::runtime_error("it is a folder");
        }
        if (mz_zip_attrib_is_symlink(info->external_fa, info->version_madeby) == MZ_OK) {
            throw std::runtime_error("it is a link");
        }
        if ((info->flag & MZ_ZIP_FLAG_ENCRYPTED) != 0) {
            throw std::runtime_error("it is encrypted");
        }
        if (info->uncompressed_size < 0 || static_cast<std::uint64_t>(info->uncompressed_size) > limit) {
            return std::nullopt;
        }
        if (mz_zip_reader_entry_open(reader.get()) != MZ_OK) {
            throw std::runtime_error("Cannot open this entry");
        }
        std::optional<std::vector<std::uint8_t>> out;
        try {
            out = read_bounded(limit, stop, [&](char* buffer, std::size_t size) -> std::int64_t {
                const int32_t n = mz_zip_reader_entry_read(reader.get(), buffer, static_cast<int32_t>(size));
                if (n < 0) {
                    throw std::runtime_error("The entry is damaged" + code_text(n));
                }
                return n;
            });
        } catch (...) {
            mz_zip_reader_entry_close(reader.get());
            throw;
        }
        mz_zip_reader_entry_close(reader.get());
        return out;
    }
    throw std::runtime_error("The entry is not in this archive");
}

std::optional<std::vector<std::uint8_t>> read_libarchive_entry(const std::vector<fs::path>& volumes, bool tar,
                                                               const std::string& entry, std::size_t limit,
                                                               const std::stop_token& stop,
                                                               std::atomic<std::uint64_t>* bytes_read) {
    [[maybe_unused]] const Utf8Names names;
    LaReader reader([&stop] { return stop.stop_requested(); }, tar, bytes_read);
    if (reader.open(volumes) != ARCHIVE_OK) {
        throw std::runtime_error(read_failure(reader));
    }
    for (;;) {
        if (stop.stop_requested()) {
            throw std::runtime_error("stopped");
        }
        archive_entry* e = nullptr;
        const int header = archive_read_next_header(reader.get(), &e);
        if (header == ARCHIVE_EOF) {
            break;
        }
        if (header < ARCHIVE_WARN) {
            throw std::runtime_error(read_failure(reader));
        }
        if (la_name(e, false) != entry) {
            continue;  // headers only: its data is skipped
        }
        const auto type = archive_entry_filetype(e);
        if (type == AE_IFDIR) {
            throw std::runtime_error("it is a folder");
        }
        if (type == AE_IFLNK || archive_entry_symlink(e) != nullptr || archive_entry_hardlink(e) != nullptr) {
            throw std::runtime_error("it is a link");
        }
        if (type != AE_IFREG) {
            throw std::runtime_error("it is a special file");
        }
        if (archive_entry_is_encrypted(e) != 0) {
            throw std::runtime_error("it is encrypted");
        }
        if (archive_entry_size_is_set(e) != 0 &&
            (archive_entry_size(e) < 0 || static_cast<std::uint64_t>(archive_entry_size(e)) > limit)) {
            return std::nullopt;
        }
        return read_bounded(limit, stop, [&](char* buffer, std::size_t size) -> std::int64_t {
            const la_ssize_t n = archive_read_data(reader.get(), buffer, size);
            if (n < 0) {
                throw std::runtime_error(archive_read_has_encrypted_entries(reader.get()) > 0
                                             ? std::string("it is encrypted")
                                             : "The entry is damaged: " + reader.error());
            }
            return static_cast<std::int64_t>(n);
        });
    }
    throw std::runtime_error("The entry is not in this archive");
}

}  // namespace

bool listable(std::string_view file_name) {
    const std::string lower = text::to_lower(file_name);
    return lower.ends_with(".jar") || is_tar(lower) || archive_formats::extractable(fs::path(lower));
}

archive_tree::Listing list(const fs::path& archive, std::size_t max_entries, const std::stop_token& stop) {
    const std::string lower = text::to_lower(fs_util::to_utf8(archive.filename()));
    if (lower.ends_with(".jar") || archive_formats::of(archive) == archive_formats::Format::Zip) {
        return list_zip(archive, max_entries, stop);
    }
    if (is_tar(lower)) {
        return list_libarchive({archive}, true, max_entries, stop);
    }
    return list_libarchive(
        archive_formats::volumes(archive, [](const fs::path& p) { return sys::exists_nofollow(p); }), false,
        max_entries, stop);
}

std::optional<std::vector<std::uint8_t>> read_entry(const fs::path& archive, const std::string& entry,
                                                    std::size_t limit, const std::stop_token& stop,
                                                    std::atomic<std::uint64_t>* bytes_read) {
    const std::string lower = text::to_lower(fs_util::to_utf8(archive.filename()));
    if (lower.ends_with(".jar") || archive_formats::of(archive) == archive_formats::Format::Zip) {
        return read_zip_entry(archive, entry, limit, stop);
    }
    if (is_tar(lower)) {
        return read_libarchive_entry({archive}, true, entry, limit, stop, bytes_read);
    }
    return read_libarchive_entry(
        archive_formats::volumes(archive, [](const fs::path& p) { return sys::exists_nofollow(p); }), false, entry,
        limit, stop, bytes_read);
}

}  // namespace archive_listing

}  // namespace fileem::ops
