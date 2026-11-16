#include "ops/io_error.h"

#include <cerrno>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace fileem::ops {

std::string reason_for(const std::error_code& code) {
    if (code == std::errc::permission_denied) {
        return "Access denied";
    }
    if (code == std::errc::no_such_file_or_directory) {
        return "Not found";
    }
    if (code == std::errc::directory_not_empty) {
        return "Folder is not empty";
    }
    if (code == std::errc::file_exists) {
        return "Already exists";
    }
    return code.message();
}

IoError::IoError(std::error_code code) : std::runtime_error(reason_for(code)), code_(code) {}

IoError::IoError(std::string message) : std::runtime_error(std::move(message)) {}

std::error_code last_error() {
#ifdef _WIN32
    return std::error_code(static_cast<int>(GetLastError()), std::system_category());
#else
    return std::error_code(errno, std::generic_category());
#endif
}

void throw_last_error() {
    throw IoError(last_error());
}

void throw_errc(std::errc e) {
    throw IoError(std::make_error_code(e));
}

}  // namespace fileem::ops
