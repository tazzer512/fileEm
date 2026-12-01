#include "ops/trash.h"

#include <atomic>
#include <chrono>
#include <ctime>
#include <fstream>
#include <optional>

#include "core/fs_util.h"
#include "core/os.h"
#include "ops/fs_ops.h"
#include "ops/io_error.h"
#ifndef _WIN32
#include "core/posix_pipe.h"
#endif

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
// <windows.h> first: the shell headers need its macros
#include <windows.h>

#include <shlobj.h>
#include <shobjidl.h>
#else
#include <fcntl.h>
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>

#include <cerrno>
extern char** environ;
#endif

namespace fileem::ops::trash {

namespace fs = std::filesystem;

std::string encode_trash_path(const fs::path& absolute) {
    const std::u8string generic = absolute.generic_u8string();
    const std::string raw(generic.begin(), generic.end());
    std::string out;
    static const char* hex = "0123456789ABCDEF";
    for (const unsigned char c : raw) {
        const bool plain = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '/' ||
                           c == '-' || c == '_' || c == '.' || c == '~';
        if (plain) {
            out += static_cast<char>(c);
        } else {
            out += '%';
            out += hex[c >> 4];
            out += hex[c & 15];
        }
    }
    if (out.size() > 1 && out.back() == '/') {
        out.pop_back();
    }
    return out;
}

void freedesktop_trash(const fs::path& p, const fs::path& data_home) {
    const fs::path trash = data_home / "Trash";
    const fs::path files = trash / "files";
    const fs::path info = trash / "info";
    std::error_code ec;
    fs::create_directories(files, ec);
    if (ec) {
        throw IoError(ec);
    }
    fs::create_directories(info, ec);
    if (ec) {
        throw IoError(ec);
    }
    // the volume of the item itself, not of a link's target: links are trashed as links
    const fs::path absolute = fs::absolute(p);
    const fs::path parent = absolute.parent_path();
    const auto here = sys::device_id(parent);
    const auto there = sys::device_id(files);
    if (absolute == parent || !here || !there || *here != *there) {
        throw IoError("Trash is not available on this volume. Use Shift+Delete to delete permanently.");
    }
    const std::string name = fs_util::display_name(p);
    std::string trash_name = name;
    fs::path info_file;
    for (int i = 2;; ++i) {
        info_file = info / fs_util::from_utf8(trash_name + ".trashinfo");
        try {
            sys::create_file_exclusive(info_file);
            break;
        } catch (const IoError& e) {
            if (!e.is(std::errc::file_exists)) {
                throw;
            }
            trash_name = name + "." + std::to_string(i);
        }
    }
    const std::time_t now = std::time(nullptr);
    std::tm local{};
#ifdef _WIN32
    localtime_s(&local, &now);
#else
    localtime_r(&now, &local);
#endif
    char date[32];
    std::strftime(date, sizeof date, "%Y-%m-%dT%H:%M:%S", &local);
    {
        std::ofstream out(info_file, std::ios::binary | std::ios::trunc);
        out << "[Trash Info]\nPath=" << encode_trash_path(absolute) << "\nDeletionDate=" << date << "\n";
        if (!out) {
            sys::remove_one(info_file);
            throw IoError("Cannot write the Trash information");
        }
    }
    try {
        sys::rename_noreplace(p, files / fs_util::from_utf8(trash_name));
    } catch (...) {
        std::error_code ignored;
        fs::remove(info_file, ignored);
        throw;
    }
}

#ifdef _WIN32

namespace {

/// Watches an IFileOperation: an item that would be deleted instead of recycled is not deleted, and
/// the operation remembers it.
class RecycleCheck final : public IFileOperationProgressSink {
public:
    bool refused() const { return refused_; }

    IFACEMETHODIMP QueryInterface(REFIID riid, void** out) override {
        if (out == nullptr) {
            return E_POINTER;
        }
        if (IsEqualIID(riid, IID_IUnknown) || IsEqualIID(riid, __uuidof(IFileOperationProgressSink))) {
            *out = static_cast<IFileOperationProgressSink*>(this);
            AddRef();
            return S_OK;
        }
        *out = nullptr;
        return E_NOINTERFACE;
    }
    IFACEMETHODIMP_(ULONG) AddRef() override { return static_cast<ULONG>(InterlockedIncrement(&refs_)); }
    IFACEMETHODIMP_(ULONG) Release() override {
        const LONG left = InterlockedDecrement(&refs_);
        if (left == 0) {
            delete this;
        }
        return static_cast<ULONG>(left);
    }

    IFACEMETHODIMP PreDeleteItem(DWORD flags, IShellItem*) override {
        if ((flags & static_cast<DWORD>(TSF_DELETE_RECYCLE_IF_POSSIBLE)) == 0) {
            refused_ = true;  // it would be deleted permanently
            return HRESULT_FROM_WIN32(ERROR_CANCELLED);
        }
        return S_OK;
    }

    IFACEMETHODIMP StartOperations() override { return S_OK; }
    IFACEMETHODIMP FinishOperations(HRESULT) override { return S_OK; }
    IFACEMETHODIMP PreRenameItem(DWORD, IShellItem*, LPCWSTR) override { return S_OK; }
    IFACEMETHODIMP PostRenameItem(DWORD, IShellItem*, LPCWSTR, HRESULT, IShellItem*) override { return S_OK; }
    IFACEMETHODIMP PreMoveItem(DWORD, IShellItem*, IShellItem*, LPCWSTR) override { return S_OK; }
    IFACEMETHODIMP PostMoveItem(DWORD, IShellItem*, IShellItem*, LPCWSTR, HRESULT, IShellItem*) override {
        return S_OK;
    }
    IFACEMETHODIMP PreCopyItem(DWORD, IShellItem*, IShellItem*, LPCWSTR) override { return S_OK; }
    IFACEMETHODIMP PostCopyItem(DWORD, IShellItem*, IShellItem*, LPCWSTR, HRESULT, IShellItem*) override {
        return S_OK;
    }
    IFACEMETHODIMP PostDeleteItem(DWORD, IShellItem*, HRESULT, IShellItem*) override { return S_OK; }
    IFACEMETHODIMP PreNewItem(DWORD, IShellItem*, LPCWSTR) override { return S_OK; }
    IFACEMETHODIMP PostNewItem(DWORD, IShellItem*, LPCWSTR, LPCWSTR, DWORD, HRESULT, IShellItem*) override {
        return S_OK;
    }
    IFACEMETHODIMP UpdateProgress(UINT, UINT) override { return S_OK; }
    IFACEMETHODIMP ResetTimer() override { return S_OK; }
    IFACEMETHODIMP PauseTimer() override { return S_OK; }
    IFACEMETHODIMP ResumeTimer() override { return S_OK; }

private:
    LONG refs_ = 1;
    bool refused_ = false;
};

class WindowsTrash final : public Backend {
public:
    bool supported() const override { return true; }

    bool move_all(const std::vector<fs::path>& paths) override {
        try {
            run(paths);
            return true;
        } catch (const IoError&) {
            return false;
        }
    }

    void move_one(const fs::path& p) override { run({p}); }

private:
    static void check(HRESULT hr, const char* what) {
        if (FAILED(hr)) {
            throw IoError(std::string(what) + " failed (0x" + std::to_string(static_cast<unsigned long>(hr)) + ")");
        }
    }

    static void run(const std::vector<fs::path>& paths) {
        const HRESULT init = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
        const bool uninit = SUCCEEDED(init);
        IFileOperation* op = nullptr;
        RecycleCheck* sink = nullptr;
        DWORD cookie = 0;
        const auto release = [&] {
            if (op != nullptr) {
                if (cookie != 0) {
                    op->Unadvise(cookie);
                }
                op->Release();
            }
            if (sink != nullptr) {
                sink->Release();
            }
            if (uninit) {
                CoUninitialize();
            }
        };
        try {
            check(CoCreateInstance(CLSID_FileOperation, nullptr, CLSCTX_ALL, IID_PPV_ARGS(&op)), "Recycle Bin");
            check(op->SetOperationFlags(FOF_ALLOWUNDO | FOF_NOCONFIRMATION | FOF_SILENT | FOF_NOERRORUI |
                                        FOFX_RECYCLEONDELETE),
                  "Recycle Bin");
            // FOF_NOCONFIRMATION answers "delete permanently?" with yes for items the Recycle Bin can't
            // take (USB sticks, network shares, too big): the sink stops those instead
            sink = new RecycleCheck();
            check(op->Advise(sink, &cookie), "Recycle Bin");
            for (const auto& p : paths) {
                IShellItem* item = nullptr;
                check(SHCreateItemFromParsingName(p.c_str(), nullptr, IID_PPV_ARGS(&item)), "Finding the item");
                const HRESULT hr = op->DeleteItem(item, nullptr);
                item->Release();
                check(hr, "Moving to the Recycle Bin");
            }
            const HRESULT performed = op->PerformOperations();
            if (sink->refused()) {
                throw IoError("The Recycle Bin is not available on this drive. Use Shift+Delete to delete permanently.");
            }
            check(performed, "Moving to the Recycle Bin");
            BOOL aborted = FALSE;
            if (FAILED(op->GetAnyOperationsAborted(&aborted)) || aborted) {
                throw IoError("Could not move to the Recycle Bin.");
            }
        } catch (...) {
            release();
            throw;
        }
        release();
    }
};

}  // namespace

std::shared_ptr<Backend> system_backend() {
    static const std::shared_ptr<Backend> backend = std::make_shared<WindowsTrash>();
    return backend;
}

#else

#if defined(__APPLE__)
/// NSFileManager trashItemAtURL (trash_mac.mm); throws IoError.
void mac_trash_item(const fs::path& p);
#endif

namespace {

/// Result of running a program: its exit code (nullopt when it could not be started) and its output.
struct Ran {
    std::optional<int> exit;
    std::string output;
};

/// Starts `args[0]` (looked up on PATH) with an argument list, waits for it and collects the first
/// bytes of its output. Never goes through a shell.
Ran run_program(const std::vector<std::string>& args, bool want_output) {
    Ran ran;
    int pipe_fds[2] = {-1, -1};
    if (posix::cloexec_pipe(pipe_fds) != 0) {
        return ran;
    }
    posix_spawn_file_actions_t actions;
    posix_spawn_file_actions_init(&actions);
    posix_spawn_file_actions_adddup2(&actions, pipe_fds[1], 1);
    posix_spawn_file_actions_adddup2(&actions, pipe_fds[1], 2);
    std::vector<char*> argv;
    for (const auto& a : args) {
        argv.push_back(const_cast<char*>(a.c_str()));
    }
    argv.push_back(nullptr);
    pid_t pid = 0;
    const int rc = ::posix_spawnp(&pid, argv[0], &actions, nullptr, argv.data(), environ);
    posix_spawn_file_actions_destroy(&actions);
    ::close(pipe_fds[1]);
    if (rc != 0) {
        ::close(pipe_fds[0]);
        return ran;
    }
    char buf[1024];
    for (;;) {
        const ssize_t n = ::read(pipe_fds[0], buf, sizeof buf);
        if (n < 0 && errno == EINTR) {
            continue;
        }
        if (n <= 0) {
            break;
        }
        if (want_output && ran.output.size() < 4096) {
            ran.output.append(buf, static_cast<std::size_t>(n));
        }
    }
    ::close(pipe_fds[0]);
    int status = 0;
    while (::waitpid(pid, &status, 0) < 0 && errno == EINTR) {
    }
    ran.exit = WIFEXITED(status) ? WEXITSTATUS(status) : -1;
    return ran;
}

#if defined(__APPLE__)

class MacTrash final : public Backend {
public:
    bool supported() const override { return true; }

    bool move_all(const std::vector<fs::path>& paths) override {
        try {
            for (const auto& p : paths) {
                mac_trash_item(p);
            }
            return true;
        } catch (const IoError&) {
            return false;  // the caller retries what is left one by one, for the message
        }
    }

    void move_one(const fs::path& p) override { mac_trash_item(p); }
};

#endif

class LinuxTrash final : public Backend {
public:
    bool supported() const override { return true; }

    bool move_all(const std::vector<fs::path>& paths) override {
        if (gio_ == Gio::Missing || paths.empty()) {
            return false;
        }
        std::vector<std::string> args{"gio", "trash", "--"};
        for (const auto& p : paths) {
            args.push_back(fs_util::to_utf8(p));
        }
        const Ran ran = run_program(args, false);
        gio_ = ran.exit ? Gio::Present : Gio::Missing;
        return ran.exit && *ran.exit == 0;
    }

    void move_one(const fs::path& p) override {
        if (!gio_trash(p)) {
            const std::string data_home = os::env("XDG_DATA_HOME");
            freedesktop_trash(p, data_home.empty() ? os::home() / ".local" / "share" : fs::path(data_home));
        }
    }

private:
    enum class Gio { Unknown, Present, Missing };

    /// Uses GIO, which knows about per-volume trash folders. False when gio is not installed.
    bool gio_trash(const fs::path& p) {
        if (gio_ == Gio::Missing) {
            return false;
        }
        const Ran ran = run_program({"gio", "trash", "--", fs_util::to_utf8(p)}, true);
        if (!ran.exit) {
            gio_ = Gio::Missing;
            return false;
        }
        gio_ = Gio::Present;
        if (*ran.exit != 0) {
            std::string out = ran.output;
            while (!out.empty() && (out.back() == '\n' || out.back() == ' ')) {
                out.pop_back();
            }
            throw IoError(out.empty() ? "gio trash failed" : out);
        }
        return true;
    }

    std::atomic<Gio> gio_{Gio::Unknown};
};

}  // namespace

std::shared_ptr<Backend> system_backend() {
#if defined(__APPLE__)
    static const std::shared_ptr<Backend> backend = std::make_shared<MacTrash>();
#else
    static const std::shared_ptr<Backend> backend = std::make_shared<LinuxTrash>();
#endif
    return backend;
}

#endif

}  // namespace fileem::ops::trash
