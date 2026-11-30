// Starting programs on Windows (CreateProcessW with a quoted argument list, ShellExecuteW for
// files). Never cmd.exe as an interpreter. Not compiled on Linux: written against the Win32 docs,
// first built by the windows-2025 CI job.
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
// <windows.h> first: the shell headers need its macros (EXTERN_C, DECLSPEC_IMPORT)
#include <windows.h>

#include <shellapi.h>

#include "core/fs_util.h"
#include "platform/process.h"

namespace fileem::platform {

namespace {

constexpr std::size_t kMaxOutput = 1 << 20;

std::wstring widen(const std::string& utf8) {
    if (utf8.empty()) {
        return {};
    }
    const int n = ::MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), nullptr, 0);
    std::wstring out(static_cast<std::size_t>(n), L'\0');
    ::MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), out.data(), n);
    return out;
}

std::string last_error(const std::string& program) {
    const DWORD code = ::GetLastError();
    return "Cannot start " + program + " (error " + std::to_string(code) + ")";
}

class WindowsLauncher final : public Launcher {
public:
    std::string start(const std::vector<std::string>& argv, const std::filesystem::path& cwd) override {
        if (argv.empty()) {
            return "No program to start.";
        }
        std::wstring command = windows_command_line(argv);
        STARTUPINFOW si{};
        si.cb = sizeof si;
        PROCESS_INFORMATION pi{};
        const std::wstring dir = cwd.wstring();
        if (!::CreateProcessW(nullptr, command.data(), nullptr, nullptr, FALSE,
                              CREATE_NO_WINDOW | CREATE_NEW_PROCESS_GROUP, nullptr, dir.empty() ? nullptr : dir.c_str(),
                              &si, &pi)) {
            return last_error(argv[0]);
        }
        ::CloseHandle(pi.hThread);
        ::CloseHandle(pi.hProcess);
        return {};
    }

    std::string start_command_line(const std::string& command_line) override {
        std::wstring command = widen(command_line);  // CreateProcessW may write to it
        if (command.empty()) {
            return "No program to start.";
        }
        STARTUPINFOW si{};
        si.cb = sizeof si;
        PROCESS_INFORMATION pi{};
        if (!::CreateProcessW(nullptr, command.data(), nullptr, nullptr, FALSE,
                              CREATE_NO_WINDOW | CREATE_NEW_PROCESS_GROUP, nullptr, nullptr, &si, &pi)) {
            return last_error(command_line);
        }
        ::CloseHandle(pi.hThread);
        ::CloseHandle(pi.hProcess);
        return {};
    }

    ProcessResult run(const std::vector<std::string>& argv, std::chrono::milliseconds timeout) override {
        ProcessResult result;
        if (argv.empty()) {
            result.error = "No program to run.";
            return result;
        }
        SECURITY_ATTRIBUTES sa{sizeof sa, nullptr, TRUE};
        HANDLE read_end = nullptr;
        HANDLE write_end = nullptr;
        if (!::CreatePipe(&read_end, &write_end, &sa, 0)) {
            result.error = last_error(argv[0]);
            return result;
        }
        ::SetHandleInformation(read_end, HANDLE_FLAG_INHERIT, 0);
        STARTUPINFOW si{};
        si.cb = sizeof si;
        si.dwFlags = STARTF_USESTDHANDLES;
        si.hStdOutput = write_end;
        si.hStdError = write_end;
        si.hStdInput = ::GetStdHandle(STD_INPUT_HANDLE);
        PROCESS_INFORMATION pi{};
        std::wstring command = windows_command_line(argv);
        const BOOL ok = ::CreateProcessW(nullptr, command.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW, nullptr,
                                         nullptr, &si, &pi);
        ::CloseHandle(write_end);
        if (!ok) {
            result.error = last_error(argv[0]);
            ::CloseHandle(read_end);
            return result;
        }
        result.started = true;
        const auto deadline = std::chrono::steady_clock::now() + timeout;
        char buffer[4096];
        for (;;) {
            DWORD available = 0;
            if (!::PeekNamedPipe(read_end, nullptr, 0, nullptr, &available, nullptr)) {
                break;  // the program closed its end
            }
            if (available > 0) {
                DWORD got = 0;
                if (::ReadFile(read_end, buffer, sizeof buffer, &got, nullptr) && got > 0 &&
                    result.output.size() < kMaxOutput) {
                    result.output.append(buffer, got);
                }
                continue;
            }
            if (::WaitForSingleObject(pi.hProcess, 20) == WAIT_OBJECT_0) {
                // drain what is left, then stop
                while (::PeekNamedPipe(read_end, nullptr, 0, nullptr, &available, nullptr) && available > 0) {
                    DWORD got = 0;
                    if (!::ReadFile(read_end, buffer, sizeof buffer, &got, nullptr) || got == 0) {
                        break;
                    }
                    if (result.output.size() < kMaxOutput) {
                        result.output.append(buffer, got);
                    }
                }
                break;
            }
            if (std::chrono::steady_clock::now() >= deadline) {
                result.timed_out = true;
                ::TerminateProcess(pi.hProcess, 1);
                break;
            }
        }
        DWORD code = 0;
        ::WaitForSingleObject(pi.hProcess, 5000);
        if (::GetExitCodeProcess(pi.hProcess, &code)) {
            result.exit_code = static_cast<int>(code);
        }
        ::CloseHandle(pi.hThread);
        ::CloseHandle(pi.hProcess);
        ::CloseHandle(read_end);
        return result;
    }

    std::string open_file(const std::filesystem::path& p) override {
        // The path is the one "file" argument: no command line is built, so "a b&c.txt" stays whole.
        const std::wstring file = p.wstring();
        const auto result =
            reinterpret_cast<INT_PTR>(::ShellExecuteW(nullptr, L"open", file.c_str(), nullptr, nullptr, SW_SHOWNORMAL));
        return result > 32 ? std::string() : "Windows could not open " + fs_util::to_utf8(p.filename());
    }
};

}  // namespace

Launcher& system_launcher() {
    static WindowsLauncher launcher;
    return launcher;
}

}  // namespace fileem::platform
#endif
