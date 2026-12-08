#pragma once
// SHA-1 and SHA-256 (FIPS 180-4), for certificate fingerprints in the preview (C++ only). Not for security decisions:
// a fingerprint is shown for people to compare. Toolkit-free.

#include <array>
#include <cstdint>
#include <span>
#include <string>

namespace fileem::sha {

std::array<std::uint8_t, 20> sha1(std::span<const std::uint8_t> data);
std::array<std::uint8_t, 32> sha256(std::span<const std::uint8_t> data);

/// "AB:CD:EF": upper-case hex bytes joined by `separator` (none when 0).
std::string hex(std::span<const std::uint8_t> bytes, char separator = ':');

}  // namespace fileem::sha
