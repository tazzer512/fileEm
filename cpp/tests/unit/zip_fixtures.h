#pragma once
// Hand-built ZIP files for the extraction tests: stored entries with any name (a NUL, "..", CP437
// bytes), a UTF-8 flag on request, and an entry whose directory declares less than it inflates to
// (a zip bomb). No ZIP library involved, so the tests don't trust what they test.

#include <cstdint>
#include <string>
#include <vector>

namespace fileem::testing {

struct ZipEntrySpec {
    std::string name;
    std::string data;        // stored as it is (ignored for `zeros`)
    bool utf8_flag = false;  // general purpose bit 11
    /// A deflate stream that inflates to this many zero bytes (0: the entry is stored).
    std::uint64_t zeros = 0;
    /// The size the headers claim (default: the real one).
    std::int64_t declared_size = -1;
    /// Non-zero: the uncompressed size is declared in a zip64 extra field instead, with this value.
    std::uint64_t zip64_size = 0;
    /// The central header's "version made by" host (0 = FAT, 3 = Unix) and the Unix mode in the external attributes'
    /// high half (like 0100755).
    std::uint32_t host = 0;
    std::uint32_t unix_mode = 0;
};

namespace zip_detail {

inline std::uint32_t crc32_update(std::uint32_t crc, const unsigned char* data, std::size_t n) {
    static const auto table = [] {
        std::vector<std::uint32_t> t(256);
        for (std::uint32_t i = 0; i < 256; ++i) {
            std::uint32_t c = i;
            for (int k = 0; k < 8; ++k) {
                c = (c & 1) != 0 ? 0xEDB88320u ^ (c >> 1) : c >> 1;
            }
            t[i] = c;
        }
        return t;
    }();
    crc = ~crc;
    for (std::size_t i = 0; i < n; ++i) {
        crc = table[(crc ^ data[i]) & 0xFF] ^ (crc >> 8);
    }
    return ~crc;
}

inline void put16(std::string& out, std::uint32_t v) {
    out += static_cast<char>(v & 0xFF);
    out += static_cast<char>((v >> 8) & 0xFF);
}
inline void put32(std::string& out, std::uint32_t v) {
    put16(out, v & 0xFFFF);
    put16(out, v >> 16);
}
inline void put64(std::string& out, std::uint64_t v) {
    put32(out, static_cast<std::uint32_t>(v & 0xFFFFFFFFu));
    put32(out, static_cast<std::uint32_t>(v >> 32));
}

/// A raw deflate stream (one fixed-Huffman block) that inflates to `zeros` zero bytes: a literal 0,
/// then matches of length 258 at distance 1, then the rest as shorter matches.
inline std::string deflate_zeros(std::uint64_t zeros) {
    std::string out;
    std::uint32_t bit_buffer = 0;
    int bit_count = 0;
    const auto bits = [&](std::uint32_t value, int n) {  // LSB first
        for (int i = 0; i < n; ++i) {
            bit_buffer |= ((value >> i) & 1u) << bit_count;
            if (++bit_count == 8) {
                out += static_cast<char>(bit_buffer);
                bit_buffer = 0;
                bit_count = 0;
            }
        }
    };
    const auto code = [&](std::uint32_t value, int n) {  // Huffman codes go MSB first
        for (int i = n - 1; i >= 0; --i) {
            bits((value >> i) & 1u, 1);
        }
    };
    bits(1, 1);  // final block
    bits(1, 2);  // fixed Huffman
    if (zeros > 0) {
        code(0x30, 8);  // literal 0
        std::uint64_t left = zeros - 1;
        while (left >= 258) {
            code(0xC5, 8);  // length 258 (symbol 285)
            code(0, 5);     // distance 1
            left -= 258;
        }
        if (left >= 3) {
            // lengths 3..10 are symbols 257..264 (7-bit codes 0000001..0001000), no extra bits
            std::uint64_t len = left;
            while (len > 0) {
                std::uint64_t step = len > 10 ? 10 : len;
                if (step < 3) {
                    // a remainder of 1 or 2 bytes: literals
                    for (std::uint64_t i = 0; i < step; ++i) {
                        code(0x30, 8);
                    }
                    len = 0;
                    break;
                }
                code(static_cast<std::uint32_t>(step - 3 + 1), 7);
                code(0, 5);
                len -= step;
            }
        } else {
            for (std::uint64_t i = 0; i < left; ++i) {
                code(0x30, 8);
            }
        }
    }
    code(0, 7);  // end of block
    if (bit_count > 0) {
        out += static_cast<char>(bit_buffer);
    }
    return out;
}

}  // namespace zip_detail

inline std::string build_zip(const std::vector<ZipEntrySpec>& entries) {
    using namespace zip_detail;
    std::string out;
    std::string central;
    for (const auto& e : entries) {
        const std::string payload = e.zeros > 0 ? deflate_zeros(e.zeros) : e.data;
        std::uint32_t crc = 0;
        if (e.zeros > 0) {
            const std::string chunk(1 << 16, '\0');
            std::uint64_t left = e.zeros;
            while (left > 0) {
                const std::size_t n = static_cast<std::size_t>(left > chunk.size() ? chunk.size() : left);
                crc = crc32_update(crc, reinterpret_cast<const unsigned char*>(chunk.data()), n);
                left -= n;
            }
        } else {
            crc = crc32_update(0, reinterpret_cast<const unsigned char*>(e.data.data()), e.data.size());
        }
        const std::uint64_t real_size = e.zeros > 0 ? e.zeros : e.data.size();
        const bool zip64 = e.zip64_size != 0;
        const std::uint32_t declared =
            zip64 ? 0xFFFFFFFFu
                  : static_cast<std::uint32_t>(e.declared_size >= 0 ? static_cast<std::uint64_t>(e.declared_size)
                                                                     : real_size);
        // zip64 extra fields: the local one holds both sizes, the central one only the one set to 0xFFFFFFFF
        std::string local_extra;
        std::string central_extra;
        if (zip64) {
            put16(local_extra, 0x0001);
            put16(local_extra, 16);
            put64(local_extra, e.zip64_size);
            put64(local_extra, payload.size());
            put16(central_extra, 0x0001);
            put16(central_extra, 8);
            put64(central_extra, e.zip64_size);
        }
        const std::uint32_t version = zip64 ? 45u : 20u;
        const std::uint32_t flags = e.utf8_flag ? 0x800u : 0u;
        const std::uint32_t method = e.zeros > 0 ? 8u : 0u;
        const std::uint32_t offset = static_cast<std::uint32_t>(out.size());

        out += "PK\x03\x04";
        put16(out, version);
        put16(out, flags);
        put16(out, method);
        put16(out, 0x6000);  // 12:00:00
        put16(out, 0x5221);  // 2021-09-01
        put32(out, crc);
        put32(out, zip64 ? 0xFFFFFFFFu : static_cast<std::uint32_t>(payload.size()));
        put32(out, declared);
        put16(out, static_cast<std::uint32_t>(e.name.size()));
        put16(out, static_cast<std::uint32_t>(local_extra.size()));
        out += e.name;
        out += local_extra;
        out += payload;

        central += "PK\x01\x02";
        put16(central, (e.host << 8) | version);  // version made by
        put16(central, version);
        put16(central, flags);
        put16(central, method);
        put16(central, 0x6000);
        put16(central, 0x5221);
        put32(central, crc);
        put32(central, static_cast<std::uint32_t>(payload.size()));
        put32(central, declared);
        put16(central, static_cast<std::uint32_t>(e.name.size()));
        put16(central, static_cast<std::uint32_t>(central_extra.size()));
        put16(central, 0);
        put16(central, 0);
        put16(central, 0);
        put32(central, e.unix_mode << 16);  // external attributes
        put32(central, offset);
        central += e.name;
        central += central_extra;
    }
    const std::uint32_t central_offset = static_cast<std::uint32_t>(out.size());
    out += central;
    out += "PK\x05\x06";
    put16(out, 0);
    put16(out, 0);
    put16(out, static_cast<std::uint32_t>(entries.size()));
    put16(out, static_cast<std::uint32_t>(entries.size()));
    put32(out, static_cast<std::uint32_t>(central.size()));
    put32(out, central_offset);
    put16(out, 0);
    return out;
}

}  // namespace fileem::testing
