#pragma once
// A failed file system call, with the short reason text the errors list shows ("Access denied",
// "Not found", "Folder is not empty", "Already exists", else the system's message). The std::error_code
// lets callers branch like Java does on AccessDeniedException / NoSuchFileException.

#include <stdexcept>
#include <string>
#include <system_error>

namespace fileem::ops {

class IoError : public std::runtime_error {
public:
    /// A failure with a system code; the message is reason_for(code).
    explicit IoError(std::error_code code);
    /// A failure with a message of our own (no system code).
    explicit IoError(std::string message);

    const std::error_code& code() const { return code_; }
    bool is(std::errc e) const { return code_ == e; }

private:
    std::error_code code_;
};

/// "Access denied", "Not found", "Folder is not empty", "Already exists", else code.message().
std::string reason_for(const std::error_code& code);

/// The code of the failing call just made (errno; GetLastError() on Windows).
std::error_code last_error();

[[noreturn]] void throw_last_error();
[[noreturn]] void throw_errc(std::errc e);

}  // namespace fileem::ops
