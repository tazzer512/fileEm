// Asked for 2026-12-08: certificate details in the preview (core/x509), with core/base64 and core/sha.
#include "core/base64.h"
#include "core/sha.h"
#include "core/x509.h"

#include <catch2/catch_test_macros.hpp>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>

using namespace fileem;

namespace {

std::vector<std::uint8_t> data_file(const std::string& name) {
    std::ifstream in(std::filesystem::path(FILEEM_TEST_DATA) / "x509" / name, std::ios::binary);
    REQUIRE(in);
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

std::span<const std::uint8_t> bytes(std::string_view s) {
    return {reinterpret_cast<const std::uint8_t*>(s.data()), s.size()};
}

std::string text_of(const std::optional<std::vector<std::uint8_t>>& v) {
    return v ? std::string(v->begin(), v->end()) : std::string("<none>");
}

bool contains(const std::string& s, const std::string& part) {
    return s.find(part) != std::string::npos;
}

constexpr std::int64_t kDec2026 = 1'796'947'200;  // 2026-12-10 00:00:00 UTC

}  // namespace

TEST_CASE("Base64 encodes and decodes, both alphabets, padding optional, white space skipped", "[base64]") {
    // RFC 4648's test vectors
    for (const auto& [plain, coded] : std::vector<std::pair<std::string, std::string>>{
             {"", ""}, {"f", "Zg=="}, {"fo", "Zm8="}, {"foo", "Zm9v"}, {"foob", "Zm9vYg=="}, {"fooba", "Zm9vYmE="},
             {"foobar", "Zm9vYmFy"}}) {
        CHECK(base64::encode(plain) == coded);
        CHECK(text_of(base64::decode(coded)) == plain);
    }
    CHECK(base64::encode(std::string("\xfb\xff", 2)) == "+/8=");
    CHECK(base64::encode(std::string("\xfb\xff", 2), true) == "-_8");
    CHECK(text_of(base64::decode("-_8")) == std::string("\xfb\xff", 2));
    CHECK(text_of(base64::decode("Zm9v\r\nYmFy\n")) == "foobar");
    CHECK(text_of(base64::decode("Zg")) == "f");
    CHECK_FALSE(base64::decode("Zm9v!"));
    CHECK(base64::first_problem("Zm9v!") == 4u);
    CHECK_FALSE(base64::decode("Z"));          // one character left over
    CHECK(base64::first_problem("Z") == 1u);
    CHECK_FALSE(base64::decode("Zg==Zg=="));   // data after the padding
    CHECK_FALSE(base64::decode("Zg="));        // half the padding
    CHECK_FALSE(base64::decode("Zm9v="));
    CHECK_FALSE(base64::first_problem("Zm9vYg=="));
}

TEST_CASE("SHA-1 and SHA-256 match the standard's examples", "[sha]") {
    CHECK(sha::hex(sha::sha256(bytes("abc")), 0) ==
          "BA7816BF8F01CFEA414140DE5DAE2223B00361A396177A9CB410FF61F20015AD");
    CHECK(sha::hex(sha::sha256(bytes("")), 0) ==
          "E3B0C44298FC1C149AFBF4C8996FB92427AE41E4649B934CA495991B7852B855");
    CHECK(sha::hex(sha::sha1(bytes("abc")), 0) == "A9993E364706816ABA3E25717850C26C9CD0D89D");
    // two blocks
    const std::string two = "abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq";
    CHECK(sha::hex(sha::sha256(bytes(two)), 0) == "248D6A61D20638B8E5C026930C3E6039A33CE45964FF2167F6ECEDD419DB06C1");
    CHECK(sha::hex(sha::sha1(bytes(two)), 0) == "84983E441C3BD26EBAAE4AA1F95129E5E54670F1");
    CHECK(sha::hex(bytes("\x01\xab")) == "01:AB");
}

TEST_CASE("a PEM certificate shows its subject, issuer, validity, serial, names, usages and fingerprints", "[x509]") {
    const auto decoded = x509::decode_file(data_file("server.pem"));
    REQUIRE(decoded);
    REQUIRE(decoded->certificates.size() == 1);
    const x509::Certificate& c = decoded->certificates[0];
    CHECK(x509::common_name(c.subject) == "test.example");
    CHECK(x509::to_string(c.subject) == "C=NL, O=fileEm Test, CN=test.example");
    CHECK(c.issuer == c.subject);
    CHECK(c.version == 3);
    CHECK(c.serial == "1A:2B:3C");
    REQUIRE(c.not_before);
    CHECK(x509::utc_text(*c.not_before) == "2026-12-08 09:58:28 UTC");
    CHECK(x509::utc_text(*c.not_after) == "2036-12-05 09:58:28 UTC");
    CHECK(c.signature_algorithm == "SHA-256 with RSA");
    CHECK(c.key_algorithm == "RSA");
    CHECK(c.key_bits == 2048);
    CHECK(c.alt_names == std::vector<std::string>{"DNS:test.example", "DNS:www.test.example", "IP:192.0.2.1"});
    CHECK(c.key_usage == std::vector<std::string>{"Digital signature", "Key encipherment"});
    CHECK(c.extended_key_usage == std::vector<std::string>{"TLS server"});
    // the fingerprints openssl x509 -fingerprint gives
    CHECK(c.sha256 == "F0:D9:E8:A6:02:69:72:2B:EA:3B:66:DC:AD:17:3C:E0:E4:7B:62:33:89:7E:C8:90:E5:2B:19:22:78:AA:51:5C");
    CHECK(c.sha1 == "07:F0:29:89:89:3E:68:C9:D5:28:2D:6F:B1:7B:BD:5E:80:D2:E6:9A");

    const std::string text = x509::to_text(*decoded, kDec2026);
    CHECK(text.starts_with("Certificate\n  Common name            test.example\n"));
    CHECK(contains(text, "  Valid until            2036-12-05 09:58:28 UTC  (valid, 3647 days left)\n"));
    CHECK(contains(text, "  Issuer                 C=NL, O=fileEm Test, CN=test.example (self-signed)\n"));
    CHECK(contains(text, "  Public key             RSA (2048 bits)\n"));
    CHECK(contains(x509::to_text(*decoded, *c.not_after + 3 * 86400), "(expired 3 days ago)"));
    CHECK(contains(x509::to_text(*decoded, *c.not_before - 2 * 86400 - 5), "(not valid yet: starts in 2 days)"));
    const std::string html = x509::to_html(*decoded, kDec2026);
    CHECK(contains(html, "<h3>test.example</h3>"));
    CHECK(contains(html, "<td class=\"l\">Serial number</td><td>1A:2B:3C</td>"));
}

TEST_CASE("a DER certificate and a chain with a key in it", "[x509]") {
    const auto der = x509::decode_file(data_file("ca-ec.der"));
    REQUIRE(der);
    REQUIRE(der->certificates.size() == 1);
    const x509::Certificate& ca = der->certificates[0];
    CHECK(x509::common_name(ca.subject) == "Test CA");
    CHECK(ca.key_algorithm == "EC");
    CHECK(ca.curve == "P-256");
    CHECK(ca.key_bits == 256);
    CHECK(ca.signature_algorithm == "ECDSA with SHA-256");
    CHECK(ca.ca == true);
    CHECK(ca.path_length == 0);
    CHECK(ca.serial == "07");
    CHECK(ca.sha1 == "38:9E:A2:25:06:B3:6B:36:CE:16:6A:10:FA:CE:51:BD:F6:C6:CE:09");

    auto chain_bytes = data_file("chain.pem");
    const std::string key = "\n-----BEGIN PRIVATE KEY-----\nAAAA\n-----END PRIVATE KEY-----\n";
    chain_bytes.insert(chain_bytes.end(), key.begin(), key.end());
    const auto chain = x509::decode_file(chain_bytes);
    REQUIRE(chain);
    REQUIRE(chain->certificates.size() == 2);
    CHECK(x509::common_name(chain->certificates[1].subject) == "Test CA");
    CHECK(chain->other_blocks == std::vector<std::string>{"PRIVATE KEY"});
    const std::string text = x509::to_text(*chain, kDec2026);
    CHECK(text.starts_with("Certificate 1 of 2\n"));
    CHECK(contains(text, "\nCertificate 2 of 2\n"));
    CHECK(contains(text, "Certificate authority  yes (path length 0)"));
    CHECK(contains(text, "Also in this file: a private key (PRIVATE KEY), not shown."));
    CHECK_FALSE(contains(text, "AAAA"));  // the key itself never shows
}

TEST_CASE("what isn't a certificate decodes to nothing, damaged ones never crash", "[x509]") {
    CHECK_FALSE(x509::decode_file(bytes("hello")));
    CHECK_FALSE(x509::decode_file(bytes("-----BEGIN CERTIFICATE-----\nnot base64!\n-----END CERTIFICATE-----\n")));
    CHECK_FALSE(x509::decode_file(bytes("-----BEGIN PRIVATE KEY-----\nAAAA\n-----END PRIVATE KEY-----\n")));
    // every cut of a real certificate fails cleanly (or still reads, when only trailing bytes went)
    const auto der = data_file("ca-ec.der");
    for (std::size_t n = 0; n < der.size(); ++n) {
        const auto cut = x509::parse(std::span(der).first(n));
        CHECK_FALSE(cut);
    }
    // and every single flipped byte is survived
    for (std::size_t i = 0; i < der.size(); ++i) {
        auto bad = der;
        bad[i] ^= 0xFF;
        (void)x509::parse(bad);
    }
    CHECK(x509::is_certificate_file("crt"));
    CHECK(x509::is_certificate_file("pem"));
    CHECK_FALSE(x509::is_certificate_file("key"));
}

// Asked for 2026-12-22: ".cer files show nothing": the ways Windows and web servers write them.
TEST_CASE("certificates are read from bare Base64, UTF-16 and PKCS#7 files", "[x509]") {
    const auto pem = x509::decode_file(data_file("server.pem"));
    REQUIRE(pem);
    const std::string print = pem->certificates.at(0).sha256;
    for (const char* name : {"bare-base64.cer", "utf16.cer"}) {
        INFO(name);
        const auto d = x509::decode_file(data_file(name));
        REQUIRE(d);
        REQUIRE(d->certificates.size() == 1);
        CHECK(d->certificates[0].sha256 == print);
    }
    for (const char* name : {"chain.p7b", "chain-der.p7b"}) {
        INFO(name);
        const auto d = x509::decode_file(data_file(name));
        REQUIRE(d);
        REQUIRE(d->certificates.size() == 2);
        CHECK(d->certificates[0].sha256 == print);
        CHECK(x509::common_name(d->certificates[1].subject) == "Test CA");
    }
    for (const char* extension : {"cer", "crt", "pem", "der", "p7b", "p7c"}) {
        INFO(extension);
        CHECK(x509::is_certificate_file(extension));
    }
    // Base64 of something else is no certificate
    const std::string other = base64::encode("just some words, not a certificate");
    CHECK_FALSE(x509::decode_file(bytes(other)));
    // a PKCS#7 file cut anywhere is refused or shows whole certificates, and never crashes
    const auto whole = data_file("chain-der.p7b");
    for (std::size_t n = 0; n < whole.size(); n += 7) {
        if (const auto d = x509::decode_file(std::span(whole).first(n))) {
            CHECK(d->certificates.size() < 3);
        }
    }
}
