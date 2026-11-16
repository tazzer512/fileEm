#pragma once
// Making finished copies durable before the source of a cross-drive move is deleted.

#include <filesystem>

namespace fileem::ops::durable {

/// Flushes one file to disk (fsync; FlushFileBuffers on Windows). Throws IoError.
void flush_file(const std::filesystem::path& p);

/// Flushes the whole file system holding `dir` (syncfs(2)); false when that is not available or
/// failed, so the caller flushes file by file. Always false on Windows.
bool sync_file_system(const std::filesystem::path& dir);

/// Whether sync_file_system can work here (Linux).
bool batching_available();

}  // namespace fileem::ops::durable
