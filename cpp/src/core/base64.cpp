#include "core/base64.h"

#include <array>

namespace fileem::base64 {

namespace {

constexpr char kStandard[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
constexpr char kUrl[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_";

constexpr std::array<std::int8_t, 256> kValues = [] {
    std::array<std::int8_t, 256> v{};
    v.fill(-1);
    for (int i = 0; i < 64; ++i) {
        v[static_cast<unsigned char>(kStandard[i])] = static_cast<std::int8_t>(i);
        v[static_cast<unsigned char>(kUrl[i])] = static_cast<std::int8_t>(i);
    }
    return v;
}();

bool space(char c) {
    return c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '\f' || c == '\v';
}

/// Decodes into `out` (when given); the offset of the first problem, or nullopt.
std::optional<std::size_t> run(std::string_view text, std::vector<std::uint8_t>* out) {
    std::uint32_t acc = 0;
    int bits = 0;
    std::size_t digits = 0;   // Base64 characters taken
    std::size_t padding = 0;  // '=' seen
    for (std::size_t i = 0; i < text.size(); ++i) {
        const char c = text[i];
        if (space(c)) {
            continue;
        }
        if (c == '=') {
            ++padding;
            if (padding > 2 || (digits + padding) % 4 == 1) {
                return i;
            }
            continue;
        }
        const std::int8_t v = kValues[static_cast<unsigned char>(c)];
        if (v < 0 || padding > 0) {
            return i;  // not Base64, or data after the padding
        }
        acc = (acc << 6) | static_cast<std::uint32_t>(v);
        bits += 6;
        ++digits;
        if (bits >= 8) {
            bits -= 8;
            if (out != nullptr) {
                out->push_back(static_cast<std::uint8_t>((acc >> bits) & 0xFF));
            }
        }
    }
    if (digits % 4 == 1 || (padding > 0 && (digits + padding) % 4 != 0)) {
        return text.size();
    }
    return std::nullopt;
}

}  // namespace

std::string encode(std::span<const std::uint8_t> data, bool url) {
    const char* alphabet = url ? kUrl : kStandard;
    std::string out;
    out.reserve((data.size() + 2) / 3 * 4);
    std::size_t i = 0;
    for (; i + 3 <= data.size(); i += 3) {
        const std::uint32_t n = (std::uint32_t{data[i]} << 16) | (std::uint32_t{data[i + 1]} << 8) | data[i + 2];
        out += alphabet[(n >> 18) & 63];
        out += alphabet[(n >> 12) & 63];
        out += alphabet[(n >> 6) & 63];
        out += alphabet[n & 63];
    }
    const std::size_t rest = data.size() - i;
    if (rest > 0) {
        std::uint32_t n = std::uint32_t{data[i]} << 16;
        if (rest == 2) {
            n |= std::uint32_t{data[i + 1]} << 8;
        }
        out += alphabet[(n >> 18) & 63];
        out += alphabet[(n >> 12) & 63];
        if (rest == 2) {
            out += alphabet[(n >> 6) & 63];
        }
        if (!url) {
            out.append(rest == 1 ? "==" : "=");
        }
    }
    return out;
}

std::optional<std::vector<std::uint8_t>> decode(std::string_view text) {
    std::vector<std::uint8_t> out;
    out.reserve(text.size() / 4 * 3 + 3);
    if (run(text, &out)) {
        return std::nullopt;
    }
    return out;
}

std::optional<std::size_t> first_problem(std::string_view text) {
    return run(text, nullptr);
}

}  // namespace fileem::base64
