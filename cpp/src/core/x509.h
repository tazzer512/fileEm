#pragma once
// Certificates for the preview (asked for 2026-12-08): X.509 certificates in PEM (Base64 between
// "-----BEGIN CERTIFICATE-----" lines, any number of them: a chain) or DER (the binary form), decoded to what people
// look for: subject and its common name, issuer, validity, serial, signature and key algorithms, alternative names,
// CA, key usages and fingerprints. Other PEM blocks (keys, requests) are named, never shown. Toolkit-free; a small
// bounded DER reader of its own (no recursion that follows the input), so a hostile file can't do more than fail.

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace fileem::x509 {

/// The most certificates read from one file.
inline constexpr std::size_t MAX_CERTIFICATES = 500;

/// A distinguished name's attributes in order, short names where there is one ("CN", "O", "C"), else the OID.
using Name = std::vector<std::pair<std::string, std::string>>;

struct Certificate {
    int version = 1;
    std::string serial;                 // hex bytes "03:A1:..."
    std::string signature_algorithm;    // "SHA-256 with RSA", or the OID
    Name subject, issuer;
    std::optional<std::int64_t> not_before, not_after;  // seconds since 1970 (UTC)
    std::string key_algorithm;          // "RSA", "EC", "Ed25519", or the OID
    int key_bits = 0;                   // 0 when unknown
    std::string curve;                  // "P-256" for EC keys
    std::vector<std::string> alt_names; // "DNS:example.com", "IP:192.0.2.1", "email:...", "URI:..."
    std::optional<bool> ca;             // basic constraints, when present
    std::optional<int> path_length;
    std::vector<std::string> key_usage, extended_key_usage;
    std::string sha256, sha1;           // fingerprints of the DER bytes
};

/// The common name (the last CN in the subject), empty when there is none.
std::string common_name(const Name& name);
/// "CN=example.com, O=Example, C=NL".
std::string to_string(const Name& name);

/// One DER-encoded certificate; nullopt when it isn't one.
std::optional<Certificate> parse(std::span<const std::uint8_t> der);

struct Decoded {
    std::vector<Certificate> certificates;
    std::vector<std::string> other_blocks;  // the labels of PEM blocks that aren't certificates ("PRIVATE KEY")
    bool truncated = false;                 // more than MAX_CERTIFICATES
};

/// A whole file: PEM blocks (text, UTF-16 too), Base64 without the BEGIN and END lines, one DER certificate, or a
/// PKCS #7 collection of them (.p7b, some .cer files). nullopt when it holds no certificate.
std::optional<Decoded> decode_file(std::span<const std::uint8_t> bytes);

/// The details as plain text (labels and values in columns) and as HTML (a table per certificate); `now` (seconds
/// since 1970) says whether each is valid yet, still valid or expired, and for how long.
std::string to_text(const Decoded& decoded, std::int64_t now);
std::string to_html(const Decoded& decoded, std::int64_t now);

/// Certificate files by extension (lower case): pem, crt, cer, der, cert, ca-bundle, p7b, p7c.
bool is_certificate_file(std::string_view extension);

/// "2026-03-01 12:00:00 UTC".
std::string utc_text(std::int64_t seconds);

}  // namespace fileem::x509
