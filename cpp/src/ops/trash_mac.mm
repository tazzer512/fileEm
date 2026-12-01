// macOS Trash: NSFileManager's trashItemAtURL, which knows about each volume's .Trashes folder and
// what Finder's "Put Back" needs. Objective-C++ only here; trash.cpp calls mac_trash_item.
#import <Foundation/Foundation.h>

#include <string>

#include "core/fs_util.h"
#include "ops/io_error.h"

namespace fileem::ops::trash {

void mac_trash_item(const std::filesystem::path& p) {
    @autoreleasepool {
        const std::string utf8 = fs_util::to_utf8(p);
        NSString* path = [[NSString alloc] initWithBytes:utf8.data()
                                                  length:utf8.size()
                                                encoding:NSUTF8StringEncoding];
        if (path == nil) {
            throw IoError("The name cannot be passed to the Trash.");
        }
        NSURL* url = [NSURL fileURLWithPath:path isDirectory:NO];
        NSError* error = nil;
        if ([[NSFileManager defaultManager] trashItemAtURL:url resultingItemURL:nil error:&error]) {
            return;
        }
        if (error != nil && [error.domain isEqualToString:NSCocoaErrorDomain] &&
            (error.code == NSFileNoSuchFileError || error.code == NSFileReadNoSuchFileError)) {
            throw IoError(std::make_error_code(std::errc::no_such_file_or_directory));
        }
        if (error != nil && [error.domain isEqualToString:NSCocoaErrorDomain] &&
            error.code == NSFeatureUnsupportedError) {
            throw IoError("Trash is not available on this volume. Use Shift+Delete to delete permanently.");
        }
        const char* reason = error != nil ? error.localizedDescription.UTF8String : nullptr;
        throw IoError(reason != nullptr && *reason != '\0' ? std::string(reason) : std::string("Could not move to the Trash."));
    }
}

}  // namespace fileem::ops::trash
