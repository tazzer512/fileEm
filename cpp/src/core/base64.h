#pragma once
// Base64 (RFC 4648) for the certificate preview and the Base64 tool (C++ only, asked for 2026-12-08). Toolkit-free.

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace fileem::base64 {

/// `data` as Base64 ("+/", padded with '='); `url`: the URL-safe alphabet ("-_") without padding.
std::string encode(std::span<const std::uint8_t> data, bool url = false);
inline std::string encode(std::string_view text, bool url = false) {
    return encode(std::span(reinterpret_cast<const std::uint8_t*>(text.data()), text.size()), url);
}

/// The bytes `text` stands for. Both alphabets are taken ("+/" and "-_"), padding is optional and white space (line
/// breaks in PEM and e-mail) is skipped. nullopt for any other character, data after padding, or a length no
/// encoder makes (a single character left over).
std::optional<std::vector<std::uint8_t>> decode(std::string_view text);

/// Where decode would fail: the 0-based offset of the first character it refuses, or of the end when the length is
/// wrong; nullopt when `text` decodes.
std::optional<std::size_t> first_problem(std::string_view text);

}  // namespace fileem::base64
