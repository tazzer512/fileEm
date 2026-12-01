// macOS Trash: NSFileManager's trashItemAtURL, which knows about each volume's .Trashes folder and
// what Finder's "Put Back" needs. Objective-C++ only here (ARC); trash.cpp calls mac_trash_item.
#import <Foundation/Foundation.h>

#include <optional>
#include <string>

#include "core/fs_util.h"
#include "ops/io_error.h"

namespace fileem::ops::trash {

namespace {

/// What went wrong, worked out inside an autorelease pool (nothing is thrown through one: an exception
/// would skip its drain).
struct Failure {
    bool not_found = false;
    std::string message;
};

std::optional<Failure> trash_item(const std::string& utf8) {
    @autoreleasepool {
        NSString* path = [[NSString alloc] initWithBytes:utf8.data()
                                                  length:utf8.size()
                                                encoding:NSUTF8StringEncoding];
        if (path == nil) {
            return Failure{false, "The name cannot be passed to the Trash."};
        }
        NSURL* url = [NSURL fileURLWithPath:path];
        NSError* error = nil;
        if ([[NSFileManager defaultManager] trashItemAtURL:url resultingItemURL:nil error:&error]) {
            return std::nullopt;
        }
        const bool cocoa = error != nil && [error.domain isEqualToString:NSCocoaErrorDomain];
        if (cocoa && (error.code == NSFileNoSuchFileError || error.code == NSFileReadNoSuchFileError)) {
            return Failure{true, {}};
        }
        if (cocoa && error.code == NSFeatureUnsupportedError) {
            return Failure{false, "Trash is not available on this volume. Use Shift+Delete to delete permanently."};
        }
        const char* reason = error != nil ? error.localizedDescription.UTF8String : nullptr;
        return Failure{false, reason != nullptr && *reason != '\0' ? std::string(reason)
                                                                   : std::string("Could not move to the Trash.")};
    }
}

}  // namespace

void mac_trash_item(const std::filesystem::path& p) {
    const auto failure = trash_item(fs_util::to_utf8(p));
    if (!failure) {
        return;
    }
    if (failure->not_found) {
        throw IoError(std::make_error_code(std::errc::no_such_file_or_directory));
    }
    throw IoError(failure->message);
}

}  // namespace fileem::ops::trash
