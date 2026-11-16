// Windows: drive letters, volume names and space through the Win32 API; the Explorer "Eject" verb.
// Not compiled on Linux: written against the Win32 docs, first built by the windows-2025 CI job.
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

#include <thread>

#include "core/fs_util.h"
#include "platform/volumes_internal.h"

namespace fileem::platform::volumes {

namespace fs = std::filesystem;

namespace {

std::string narrow(const wchar_t* s) {
    return fs_util::to_utf8(fs::path(s));
}

}  // namespace

StoreInfo system_store_info(const fs::path& root) {
    // An empty card reader or CD drive must fail quietly, not open a "Insert a disk" dialog.
    DWORD previous = 0;
    ::SetThreadErrorMode(SEM_FAILCRITICALERRORS, &previous);
    const std::wstring path = root.wstring();
    StoreInfo info;
    const UINT type = ::GetDriveTypeW(path.c_str());
    info.removable = type == DRIVE_REMOVABLE || type == DRIVE_CDROM;
    wchar_t name[MAX_PATH + 1] = {};
    if (::GetVolumeInformationW(path.c_str(), name, MAX_PATH, nullptr, nullptr, nullptr, nullptr, 0)) {
        info.name = narrow(name);
    }
    ULARGE_INTEGER free_to_caller{};
    ULARGE_INTEGER total{};
    ULARGE_INTEGER free_total{};
    if (::GetDiskFreeSpaceExW(path.c_str(), &free_to_caller, &total, &free_total)) {
        info.free = static_cast<std::int64_t>(free_to_caller.QuadPart);
        info.total = static_cast<std::int64_t>(total.QuadPart);
    } else {
        ::SetThreadErrorMode(previous, nullptr);
        throw std::runtime_error("no space information");
    }
    ::SetThreadErrorMode(previous, nullptr);
    return info;
}

std::vector<Volume> list_system(StoreLookup& lookup) {
    std::vector<Volume> out;
    const DWORD mask = ::GetLogicalDrives();
    for (int i = 0; i < 26; ++i) {
        if ((mask & (1U << i)) == 0) {
            continue;
        }
        const std::string letter = std::string(1, static_cast<char>('A' + i)) + ":";
        const fs::path root = fs::path(letter + "\\");
        const auto info = lookup.info(root);
        out.emplace_back(root, windows_label(letter, info), windows_kind(letter, info && info->removable),
                         info ? info->free : -1, info ? info->total : -1);
    }
    return out;
}

std::vector<fs::path> same_drive(const fs::path& root) {
    return {root};
}

namespace {

bool drive_present(const std::string& letter) {
    const DWORD mask = ::GetLogicalDrives();
    const int index = std::toupper(static_cast<unsigned char>(letter[0])) - 'A';
    return index >= 0 && index < 26 && (mask & (1U << index)) != 0;
}

class WindowsEjector final : public Ejector {
public:
    explicit WindowsEjector(Launcher& launcher) : launcher_(launcher) {}

    void eject(const std::vector<fs::path>& roots) override {
        std::string drive = fs_util::to_utf8(roots.at(0));
        while (!drive.empty() && (drive.back() == '\\' || drive.back() == '/')) {
            drive.pop_back();
        }
        if (drive.size() != 2 || drive[1] != ':' || !std::isalpha(static_cast<unsigned char>(drive[0]))) {
            throw EjectError("Only drive letters can be ejected.");  // also keeps the script below injection free
        }
        const auto result = launcher_.run(
            {"powershell.exe", "-NoProfile", "-NonInteractive", "-Command",
             "(New-Object -ComObject Shell.Application).Namespace(17).ParseName('" + drive + "').InvokeVerb('Eject')"},
            std::chrono::minutes(2));
        if (!result.started) {
            throw EjectError(result.error);
        }
        if (result.timed_out) {
            throw EjectError("The drive did not respond.");
        }
        if (result.exit_code != 0) {
            throw EjectError(eject_error(result.output));
        }
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(15);
        while (std::chrono::steady_clock::now() < deadline) {
            if (!drive_present(drive)) {
                return;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(250));
        }
        throw EjectError("Windows could not eject the drive. Close any files or programs using it and try again.");
    }

private:
    Launcher& launcher_;
};

}  // namespace

std::unique_ptr<Ejector> make_system_ejector(Launcher& launcher) {
    return std::make_unique<WindowsEjector>(launcher);
}

}  // namespace fileem::platform::volumes
#endif
