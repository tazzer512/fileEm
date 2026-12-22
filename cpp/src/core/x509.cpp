#include "core/x509.h"

#include "core/base64.h"
#include "core/sha.h"

#include <array>
#include <cstdio>

namespace fileem::x509 {

namespace {

// ---- DER ----

struct Tlv {
    std::uint8_t tag = 0;  // the identifier octet (class, constructed bit, number < 31)
    std::span<const std::uint8_t> value;
    std::span<const std::uint8_t> whole;  // tag, length and value
};

/// Reads the elements of a DER sequence's contents one after another.
class Der {
public:
    explicit Der(std::span<const std::uint8_t> data) : d_(data) {}

    bool done() const { return pos_ >= d_.size(); }

    /// The next element; nullopt when it is malformed (high tag numbers, indefinite or overlong lengths).
    std::optional<Tlv> next() {
        if (pos_ + 2 > d_.size()) {
            return std::nullopt;
        }
        const std::size_t start = pos_;
        const std::uint8_t tag = d_[pos_++];
        if ((tag & 0x1F) == 0x1F) {
            return std::nullopt;  // X.509 uses no high tag numbers
        }
        std::size_t len = d_[pos_++];
        if (len & 0x80) {
            const std::size_t n = len & 0x7F;
            if (n == 0 || n > 4 || pos_ + n > d_.size()) {
                return std::nullopt;
            }
            len = 0;
            for (std::size_t i = 0; i < n; ++i) {
                len = (len << 8) | d_[pos_++];
            }
        }
        if (len > d_.size() - pos_) {
            return std::nullopt;
        }
        Tlv t{tag, d_.subspan(pos_, len), d_.subspan(start, pos_ - start + len)};
        pos_ += len;
        return t;
    }

    /// The next element if it has `tag`; else nothing is taken.
    std::optional<Tlv> next_if(std::uint8_t tag) {
        if (pos_ < d_.size() && d_[pos_] == tag) {
            return next();
        }
        return std::nullopt;
    }

private:
    std::span<const std::uint8_t> d_;
    std::size_t pos_ = 0;
};

constexpr std::uint8_t kInteger = 0x02, kBitString = 0x03, kOctetString = 0x04, kOid = 0x06,
                       kSequence = 0x30, kSet = 0x31, kBoolean = 0x01;

std::string oid_text(std::span<const std::uint8_t> v) {
    std::string out;
    std::uint64_t n = 0;
    bool first = true;
    for (std::size_t i = 0; i < v.size(); ++i) {
        if (n > (std::uint64_t{1} << 56)) {
            return "?";
        }
        n = (n << 7) | (v[i] & 0x7F);
        if ((v[i] & 0x80) == 0) {
            if (first) {
                const std::uint64_t a = n < 40 ? 0 : n < 80 ? 1 : 2;
                out = std::to_string(a) + "." + std::to_string(n - a * 40);
                first = false;
            } else {
                out += "." + std::to_string(n);
            }
            n = 0;
        }
    }
    return out;
}

const char* lookup(const std::string& oid, std::span<const std::pair<const char*, const char*>> table) {
    for (const auto& [key, value] : table) {
        if (oid == key) {
            return value;
        }
    }
    return nullptr;
}

constexpr std::pair<const char*, const char*> kAttributes[] = {
    {"2.5.4.3", "CN"},          {"2.5.4.6", "C"},           {"2.5.4.7", "L"},
    {"2.5.4.8", "ST"},          {"2.5.4.9", "street"},      {"2.5.4.10", "O"},
    {"2.5.4.11", "OU"},         {"2.5.4.5", "serialNumber"}, {"2.5.4.4", "SN"},
    {"2.5.4.42", "GN"},         {"2.5.4.12", "title"},      {"2.5.4.97", "organizationIdentifier"},
    {"1.2.840.113549.1.9.1", "emailAddress"},             {"0.9.2342.19200300.100.1.25", "DC"},
    {"0.9.2342.19200300.100.1.1", "UID"},
};

constexpr std::pair<const char*, const char*> kAlgorithms[] = {
    {"1.2.840.113549.1.1.1", "RSA"},
    {"1.2.840.113549.1.1.4", "MD5 with RSA"},
    {"1.2.840.113549.1.1.5", "SHA-1 with RSA"},
    {"1.2.840.113549.1.1.10", "RSA-PSS"},
    {"1.2.840.113549.1.1.11", "SHA-256 with RSA"},
    {"1.2.840.113549.1.1.12", "SHA-384 with RSA"},
    {"1.2.840.113549.1.1.13", "SHA-512 with RSA"},
    {"1.2.840.10045.2.1", "EC"},
    {"1.2.840.10045.4.1", "ECDSA with SHA-1"},
    {"1.2.840.10045.4.3.2", "ECDSA with SHA-256"},
    {"1.2.840.10045.4.3.3", "ECDSA with SHA-384"},
    {"1.2.840.10045.4.3.4", "ECDSA with SHA-512"},
    {"1.3.101.112", "Ed25519"},
    {"1.3.101.113", "Ed448"},
    {"1.3.101.110", "X25519"},
    {"1.2.840.10040.4.1", "DSA"},
    {"1.2.840.10040.4.3", "DSA with SHA-1"},
    {"2.16.840.1.101.3.4.3.2", "DSA with SHA-256"},
};

constexpr std::pair<const char*, const char*> kCurves[] = {
    {"1.2.840.10045.3.1.7", "P-256"}, {"1.3.132.0.34", "P-384"}, {"1.3.132.0.35", "P-521"},
    {"1.3.132.0.10", "secp256k1"},    {"1.2.840.10045.3.1.1", "P-192"}, {"1.3.132.0.33", "P-224"},
};

constexpr std::pair<const char*, const char*> kExtendedUsages[] = {
    {"1.3.6.1.5.5.7.3.1", "TLS server"},     {"1.3.6.1.5.5.7.3.2", "TLS client"},
    {"1.3.6.1.5.5.7.3.3", "Code signing"},   {"1.3.6.1.5.5.7.3.4", "E-mail protection"},
    {"1.3.6.1.5.5.7.3.8", "Time stamping"},  {"1.3.6.1.5.5.7.3.9", "OCSP signing"},
    {"2.5.29.37.0", "Any"},
};

constexpr int kCurveBits[] = {256, 384, 521, 256, 192, 224};

void append_utf8(std::string& out, std::uint32_t cp) {
    if (cp < 0x20 || cp == 0x7F || (cp >= 0xD800 && cp < 0xE000) || cp > 0x10FFFF) {
        out += "\xEF\xBF\xBD";  // control characters and broken code points: U+FFFD
        return;
    }
    if (cp < 0x80) {
        out += static_cast<char>(cp);
    } else if (cp < 0x800) {
        out += static_cast<char>(0xC0 | (cp >> 6));
        out += static_cast<char>(0x80 | (cp & 0x3F));
    } else if (cp < 0x10000) {
        out += static_cast<char>(0xE0 | (cp >> 12));
        out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
        out += static_cast<char>(0x80 | (cp & 0x3F));
    } else {
        out += static_cast<char>(0xF0 | (cp >> 18));
        out += static_cast<char>(0x80 | ((cp >> 12) & 0x3F));
        out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
        out += static_cast<char>(0x80 | (cp & 0x3F));
    }
}

/// A directory string as UTF-8 (UTF8String checked, BMPString and UniversalString converted, the rest as Latin-1).
std::string string_value(const Tlv& t) {
    std::string out;
    const auto v = t.value;
    if (t.tag == 0x1E) {  // BMPString: UTF-16BE
        for (std::size_t i = 0; i + 1 < v.size(); i += 2) {
            std::uint32_t cp = (std::uint32_t{v[i]} << 8) | v[i + 1];
            if (cp >= 0xD800 && cp < 0xDC00 && i + 3 < v.size()) {
                const std::uint32_t lo = (std::uint32_t{v[i + 2]} << 8) | v[i + 3];
                if (lo >= 0xDC00 && lo < 0xE000) {
                    cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
                    i += 2;
                }
            }
            append_utf8(out, cp);
        }
    } else if (t.tag == 0x1C) {  // UniversalString: UTF-32BE
        for (std::size_t i = 0; i + 3 < v.size(); i += 4) {
            append_utf8(out, (std::uint32_t{v[i]} << 24) | (std::uint32_t{v[i + 1]} << 16) |
                                 (std::uint32_t{v[i + 2]} << 8) | v[i + 3]);
        }
    } else if (t.tag == 0x0C) {  // UTF8String: decoded and checked
        std::size_t i = 0;
        while (i < v.size()) {
            const std::uint8_t c = v[i];
            int n = c < 0x80 ? 0 : (c & 0xE0) == 0xC0 ? 1 : (c & 0xF0) == 0xE0 ? 2 : (c & 0xF8) == 0xF0 ? 3 : -1;
            if (n < 0 || i + static_cast<std::size_t>(n) >= v.size() + (n == 0 ? 1 : 0)) {
                append_utf8(out, 0xFFFD);
                ++i;
                continue;
            }
            std::uint32_t cp = n == 0 ? c : c & (0x3F >> n);
            bool ok = true;
            for (int k = 1; k <= n; ++k) {
                if (i + k >= v.size() || (v[i + k] & 0xC0) != 0x80) {
                    ok = false;
                    break;
                }
                cp = (cp << 6) | (v[i + k] & 0x3F);
            }
            if (!ok) {
                append_utf8(out, 0xFFFD);
                ++i;
                continue;
            }
            append_utf8(out, cp);
            i += static_cast<std::size_t>(n) + 1;
        }
    } else {  // PrintableString, IA5String, TeletexString, VisibleString: one byte a character
        for (const std::uint8_t c : v) {
            append_utf8(out, c);
        }
    }
    return out;
}

std::optional<Name> parse_name(const Tlv& t) {
    if (t.tag != kSequence) {
        return std::nullopt;
    }
    Name out;
    Der rdns(t.value);
    while (!rdns.done()) {
        const auto set = rdns.next();
        if (!set || set->tag != kSet) {
            return std::nullopt;
        }
        Der atvs(set->value);
        while (!atvs.done()) {
            const auto atv = atvs.next();
            if (!atv || atv->tag != kSequence) {
                return std::nullopt;
            }
            Der parts(atv->value);
            const auto oid = parts.next();
            const auto value = parts.next();
            if (!oid || oid->tag != kOid || !value) {
                return std::nullopt;
            }
            const std::string id = oid_text(oid->value);
            const char* name = lookup(id, kAttributes);
            out.emplace_back(name != nullptr ? name : id, string_value(*value));
        }
    }
    return out;
}

std::int64_t days_from_civil(std::int64_t y, unsigned m, unsigned d) {
    y -= m <= 2;
    const std::int64_t era = (y >= 0 ? y : y - 399) / 400;
    const unsigned yoe = static_cast<unsigned>(y - era * 400);
    const unsigned doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    const unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + static_cast<std::int64_t>(doe) - 719468;
}

std::optional<std::int64_t> parse_time(const Tlv& t) {
    const std::string s(t.value.begin(), t.value.end());
    std::size_t at = 0;
    auto digits = [&](std::size_t n) -> std::optional<int> {
        if (at + n > s.size()) {
            return std::nullopt;
        }
        int v = 0;
        for (std::size_t i = 0; i < n; ++i) {
            const char c = s[at + i];
            if (c < '0' || c > '9') {
                return std::nullopt;
            }
            v = v * 10 + (c - '0');
        }
        at += n;
        return v;
    };
    std::optional<int> year;
    if (t.tag == 0x17) {  // UTCTime: YYMMDDHHMM[SS]Z
        year = digits(2);
        if (year) {
            year = *year < 50 ? 2000 + *year : 1900 + *year;
        }
    } else if (t.tag == 0x18) {  // GeneralizedTime: YYYYMMDDHHMM[SS]Z
        year = digits(4);
    } else {
        return std::nullopt;
    }
    const auto month = digits(2), day = digits(2), hour = digits(2), minute = digits(2);
    if (!year || !month || !day || !hour || !minute || *month < 1 || *month > 12 || *day < 1 || *day > 31 ||
        *hour > 23 || *minute > 59) {
        return std::nullopt;
    }
    int second = 0;
    if (at < s.size() && s[at] >= '0' && s[at] <= '9') {
        const auto sec = digits(2);
        if (!sec || *sec > 60) {
            return std::nullopt;
        }
        second = *sec;
    }
    return days_from_civil(*year, static_cast<unsigned>(*month), static_cast<unsigned>(*day)) * 86400 +
           *hour * 3600 + *minute * 60 + second;
}

/// The bit count of a big-endian unsigned integer (leading zero bytes and bits dropped).
int bit_length(std::span<const std::uint8_t> v) {
    std::size_t i = 0;
    while (i < v.size() && v[i] == 0) {
        ++i;
    }
    if (i == v.size()) {
        return 0;
    }
    int bits = static_cast<int>((v.size() - i) * 8);
    for (std::uint8_t top = v[i]; (top & 0x80) == 0; top = static_cast<std::uint8_t>(top << 1)) {
        --bits;
    }
    return bits;
}

void parse_key(const Tlv& spki, Certificate& c) {
    Der parts(spki.value);
    const auto algorithm = parts.next();
    const auto key = parts.next();
    if (!algorithm || algorithm->tag != kSequence) {
        return;
    }
    Der alg(algorithm->value);
    const auto oid = alg.next();
    if (!oid || oid->tag != kOid) {
        return;
    }
    const std::string id = oid_text(oid->value);
    const char* name = lookup(id, kAlgorithms);
    c.key_algorithm = name != nullptr ? name : id;
    if (id == "1.2.840.10045.2.1") {  // EC: the curve is the parameter
        if (const auto curve = alg.next(); curve && curve->tag == kOid) {
            const std::string cid = oid_text(curve->value);
            for (std::size_t i = 0; i < std::size(kCurves); ++i) {
                if (cid == kCurves[i].first) {
                    c.curve = kCurves[i].second;
                    c.key_bits = kCurveBits[i];
                }
            }
            if (c.curve.empty()) {
                c.curve = cid;
            }
        }
    } else if (id == "1.3.101.112") {
        c.key_bits = 256;
    } else if (id == "1.3.101.113") {
        c.key_bits = 456;
    } else if ((id == "1.2.840.113549.1.1.1" || id == "1.2.840.113549.1.1.10") && key && key->tag == kBitString &&
               !key->value.empty()) {
        Der rsa(key->value.subspan(1));  // after the unused-bits octet
        if (const auto seq = rsa.next(); seq && seq->tag == kSequence) {
            Der ints(seq->value);
            if (const auto modulus = ints.next(); modulus && modulus->tag == kInteger) {
                c.key_bits = bit_length(modulus->value);
            }
        }
    }
}

void parse_extension(const std::string& id, std::span<const std::uint8_t> value, Certificate& c) {
    Der outer(value);
    const auto v = outer.next();
    if (!v) {
        return;
    }
    if (id == "2.5.29.17" && v->tag == kSequence) {  // subject alternative names
        Der names(v->value);
        while (!names.done()) {
            const auto n = names.next();
            if (!n) {
                return;
            }
            switch (n->tag) {
                case 0x81:
                    c.alt_names.push_back("email:" + string_value({0x16, n->value, n->whole}));
                    break;
                case 0x82:
                    c.alt_names.push_back("DNS:" + string_value({0x16, n->value, n->whole}));
                    break;
                case 0x86:
                    c.alt_names.push_back("URI:" + string_value({0x16, n->value, n->whole}));
                    break;
                case 0x87:
                    if (n->value.size() == 4) {
                        c.alt_names.push_back("IP:" + std::to_string(n->value[0]) + "." + std::to_string(n->value[1]) +
                                              "." + std::to_string(n->value[2]) + "." + std::to_string(n->value[3]));
                    } else if (n->value.size() == 16) {
                        std::string ip;
                        for (std::size_t i = 0; i < 16; i += 2) {
                            char part[8];
                            std::snprintf(part, sizeof part, "%x", (n->value[i] << 8) | n->value[i + 1]);
                            ip += (i > 0 ? ":" : "") + std::string(part);
                        }
                        c.alt_names.push_back("IP:" + ip);
                    }
                    break;
                default:
                    break;  // other names (directory names, other forms) aren't shown
            }
        }
    } else if (id == "2.5.29.19" && v->tag == kSequence) {  // basic constraints
        Der parts(v->value);
        bool ca = false;
        if (const auto flag = parts.next_if(kBoolean); flag && flag->value.size() == 1) {
            ca = flag->value[0] != 0;
        }
        c.ca = ca;
        if (const auto len = parts.next_if(kInteger); len && !len->value.empty() && len->value.size() <= 2) {
            int n = 0;
            for (const std::uint8_t b : len->value) {
                n = (n << 8) | b;
            }
            c.path_length = n;
        }
    } else if (id == "2.5.29.15" && v->tag == kBitString && v->value.size() >= 2) {  // key usage
        static constexpr const char* names[] = {"Digital signature", "Non-repudiation", "Key encipherment",
                                                "Data encipherment", "Key agreement",   "Certificate signing",
                                                "CRL signing",       "Encipher only",   "Decipher only"};
        for (std::size_t bit = 0; bit < std::size(names); ++bit) {
            const std::size_t byte = 1 + bit / 8;
            if (byte < v->value.size() && (v->value[byte] & (0x80 >> (bit % 8))) != 0) {
                c.key_usage.emplace_back(names[bit]);
            }
        }
    } else if (id == "2.5.29.37" && v->tag == kSequence) {  // extended key usage
        Der usages(v->value);
        while (!usages.done()) {
            const auto u = usages.next();
            if (!u || u->tag != kOid) {
                return;
            }
            const std::string uid = oid_text(u->value);
            const char* name = lookup(uid, kExtendedUsages);
            c.extended_key_usage.emplace_back(name != nullptr ? name : uid);
        }
    }
}

std::string hex_colons(std::span<const std::uint8_t> v) {
    // a serial's leading zero byte (there to keep it positive) isn't part of the number people see
    if (v.size() > 1 && v[0] == 0) {
        v = v.subspan(1);
    }
    return sha::hex(v);
}

std::string escape_html(std::string_view s) {
    std::string out;
    for (const char c : s) {
        switch (c) {
            case '<':
                out += "&lt;";
                break;
            case '>':
                out += "&gt;";
                break;
            case '&':
                out += "&amp;";
                break;
            case '"':
                out += "&quot;";
                break;
            default:
                out += c;
        }
    }
    return out;
}

std::string join(const std::vector<std::string>& v, const char* sep = ", ") {
    std::string out;
    for (const auto& s : v) {
        if (!out.empty()) {
            out += sep;
        }
        out += s;
    }
    return out;
}

/// "valid, 84 days left", "expired 3 days ago", "not valid yet (from in 2 days)".
std::string validity(const Certificate& c, std::int64_t now) {
    auto days = [](std::int64_t s) {
        const std::int64_t d = s / 86400;
        return d == 1 ? std::string("1 day") : std::to_string(d) + " days";
    };
    if (c.not_before && now < *c.not_before) {
        return "not valid yet: starts in " + days(*c.not_before - now);
    }
    if (c.not_after && now > *c.not_after) {
        return "expired " + days(now - *c.not_after) + " ago";
    }
    if (c.not_after) {
        return "valid, " + days(*c.not_after - now) + " left";
    }
    return {};
}

/// The rows shown for a certificate: (label, value).
std::vector<std::pair<std::string, std::string>> rows(const Certificate& c, std::int64_t now) {
    std::vector<std::pair<std::string, std::string>> r;
    r.emplace_back("Common name", common_name(c.subject));
    r.emplace_back("Subject", to_string(c.subject));
    r.emplace_back("Issuer", to_string(c.issuer) + (c.subject == c.issuer ? " (self-signed)" : ""));
    if (c.not_before) {
        r.emplace_back("Valid from", utc_text(*c.not_before));
    }
    if (c.not_after) {
        r.emplace_back("Valid until", utc_text(*c.not_after) + "  (" + validity(c, now) + ")");
    }
    r.emplace_back("Serial number", c.serial);
    if (!c.alt_names.empty()) {
        r.emplace_back("Alternative names", join(c.alt_names));
    }
    std::string key = c.key_algorithm;
    if (!c.curve.empty()) {
        key += " " + c.curve;
    }
    if (c.key_bits > 0) {
        key += " (" + std::to_string(c.key_bits) + " bits)";
    }
    r.emplace_back("Public key", key);
    r.emplace_back("Signature", c.signature_algorithm);
    if (c.ca) {
        std::string ca = *c.ca ? "yes" : "no";
        if (*c.ca && c.path_length) {
            ca += " (path length " + std::to_string(*c.path_length) + ")";
        }
        r.emplace_back("Certificate authority", ca);
    }
    if (!c.key_usage.empty()) {
        r.emplace_back("Key usage", join(c.key_usage));
    }
    if (!c.extended_key_usage.empty()) {
        r.emplace_back("Extended key usage", join(c.extended_key_usage));
    }
    r.emplace_back("Version", std::to_string(c.version));
    r.emplace_back("SHA-256 fingerprint", c.sha256);
    r.emplace_back("SHA-1 fingerprint", c.sha1);
    return r;
}

std::string block_name(const std::string& label) {
    if (label.find("PRIVATE KEY") != std::string::npos) {
        return "a private key (" + label + "), not shown";
    }
    if (label.find("PUBLIC KEY") != std::string::npos) {
        return "a public key (" + label + ")";
    }
    if (label.find("REQUEST") != std::string::npos) {
        return "a certificate request (" + label + ")";
    }
    return "a " + label + " block";
}

}  // namespace

std::string common_name(const Name& name) {
    std::string cn;
    for (const auto& [key, value] : name) {
        if (key == "CN") {
            cn = value;
        }
    }
    return cn;
}

std::string to_string(const Name& name) {
    std::string out;
    for (const auto& [key, value] : name) {
        if (!out.empty()) {
            out += ", ";
        }
        out += key + "=" + value;
    }
    return out;
}

std::string utc_text(std::int64_t seconds) {
    std::int64_t days = seconds / 86400;
    std::int64_t rest = seconds % 86400;
    if (rest < 0) {
        rest += 86400;
        --days;
    }
    // civil_from_days
    days += 719468;
    const std::int64_t era = (days >= 0 ? days : days - 146096) / 146097;
    const auto doe = static_cast<unsigned>(days - era * 146097);
    const unsigned yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    const std::int64_t y0 = static_cast<std::int64_t>(yoe) + era * 400;
    const unsigned doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    const unsigned mp = (5 * doy + 2) / 153;
    const unsigned d = doy - (153 * mp + 2) / 5 + 1;
    const unsigned m = mp < 10 ? mp + 3 : mp - 9;
    const std::int64_t y = y0 + (m <= 2);
    char buf[96];
    std::snprintf(buf, sizeof buf, "%04lld-%02u-%02u %02lld:%02lld:%02lld UTC", static_cast<long long>(y), m, d,
                  static_cast<long long>(rest / 3600), static_cast<long long>(rest / 60 % 60),
                  static_cast<long long>(rest % 60));
    return buf;
}

std::optional<Certificate> parse(std::span<const std::uint8_t> der) {
    Der top(der);
    const auto cert = top.next();
    if (!cert || cert->tag != kSequence) {
        return std::nullopt;
    }
    Der parts(cert->value);
    const auto tbs = parts.next();
    const auto sig_alg = parts.next();
    if (!tbs || tbs->tag != kSequence || !sig_alg || sig_alg->tag != kSequence) {
        return std::nullopt;
    }
    Certificate c;
    Der fields(tbs->value);
    if (const auto version = fields.next_if(0xA0)) {  // [0] EXPLICIT version
        Der v(version->value);
        if (const auto n = v.next(); n && n->tag == kInteger && n->value.size() == 1) {
            c.version = n->value[0] + 1;
        }
    }
    const auto serial = fields.next();
    const auto inner_alg = fields.next();
    const auto issuer = fields.next();
    const auto validity = fields.next();
    const auto subject = fields.next();
    const auto spki = fields.next();
    if (!serial || serial->tag != kInteger || !inner_alg || !issuer || !validity || validity->tag != kSequence ||
        !subject || !spki || spki->tag != kSequence) {
        return std::nullopt;
    }
    c.serial = hex_colons(serial->value);
    const auto issuer_name = parse_name(*issuer);
    const auto subject_name = parse_name(*subject);
    if (!issuer_name || !subject_name) {
        return std::nullopt;
    }
    c.issuer = *issuer_name;
    c.subject = *subject_name;
    Der times(validity->value);
    if (const auto from = times.next()) {
        c.not_before = parse_time(*from);
    }
    if (const auto until = times.next()) {
        c.not_after = parse_time(*until);
    }
    {
        Der alg(sig_alg->value);
        if (const auto oid = alg.next(); oid && oid->tag == kOid) {
            const std::string id = oid_text(oid->value);
            const char* name = lookup(id, kAlgorithms);
            c.signature_algorithm = name != nullptr ? name : id;
        }
    }
    parse_key(*spki, c);
    // [1] and [2] unique ids are skipped; [3] holds the extensions
    while (!fields.done()) {
        const auto f = fields.next();
        if (!f) {
            break;
        }
        if (f->tag != 0xA3) {
            continue;
        }
        Der wrapper(f->value);
        const auto list = wrapper.next();
        if (!list || list->tag != kSequence) {
            break;
        }
        Der extensions(list->value);
        while (!extensions.done()) {
            const auto ext = extensions.next();
            if (!ext || ext->tag != kSequence) {
                break;
            }
            Der e(ext->value);
            const auto oid = e.next();
            e.next_if(kBoolean);  // critical
            const auto value = e.next();
            if (oid && oid->tag == kOid && value && value->tag == kOctetString) {
                parse_extension(oid_text(oid->value), value->value, c);
            }
        }
    }
    const auto whole = cert->whole;
    c.sha256 = sha::hex(sha::sha256(whole));
    c.sha1 = sha::hex(sha::sha1(whole));
    return c;
}

namespace {

/// The certificates of a PKCS #7 / CMS "signed data" (RFC 5652): what Windows calls a certificate chain. False when
/// `der` isn't one.
bool read_pkcs7(std::span<const std::uint8_t> der, Decoded& out) {
    const auto content = Der(der).next();
    if (!content || content->tag != kSequence) {
        return false;
    }
    Der info(content->value);
    const auto type = info.next();
    const auto wrapped = info.next();
    if (!type || type->tag != kOid || oid_text(type->value) != "1.2.840.113549.1.7.2" || !wrapped || wrapped->tag != 0xA0) {
        return false;
    }
    const auto signed_data = Der(wrapped->value).next();
    if (!signed_data || signed_data->tag != kSequence) {
        return false;
    }
    Der fields(signed_data->value);
    while (!fields.done()) {
        const auto f = fields.next();
        if (!f) {
            return false;
        }
        if (f->tag != 0xA0) {
            continue;
        }
        Der list(f->value);
        while (!list.done()) {
            const auto one = list.next();
            if (!one) {
                break;
            }
            if (out.certificates.size() >= MAX_CERTIFICATES) {
                out.truncated = true;
                break;
            }
            if (auto c = parse(one->whole)) {
                out.certificates.push_back(std::move(*c));
            }
        }
        break;
    }
    return true;
}

/// One certificate, or a collection of them.
bool read_der(std::span<const std::uint8_t> der, Decoded& out) {
    if (auto c = parse(der)) {
        out.certificates.push_back(std::move(*c));
        return true;
    }
    return read_pkcs7(der, out);
}

}  // namespace

std::optional<Decoded> decode_file(std::span<const std::uint8_t> bytes) {
    Decoded out;
    std::string converted;  // UTF-16 text (saved by a Windows editor), read as if it were UTF-8
    if (bytes.size() >= 2 && ((bytes[0] == 0xFF && bytes[1] == 0xFE) || (bytes[0] == 0xFE && bytes[1] == 0xFF))) {
        const std::size_t high = bytes[0] == 0xFF ? 1 : 0;
        for (std::size_t i = 2; i + 1 < bytes.size(); i += 2) {
            const bool plain = bytes[i + high] == 0 && bytes[i + 1 - high] < 0x80;
            converted += plain ? static_cast<char>(bytes[i + 1 - high]) : '?';
        }
        bytes = std::span(reinterpret_cast<const std::uint8_t*>(converted.data()), converted.size());
    } else if (bytes.size() >= 3 && bytes[0] == 0xEF && bytes[1] == 0xBB && bytes[2] == 0xBF) {
        bytes = bytes.subspan(3);
    }
    const std::string_view text(reinterpret_cast<const char*>(bytes.data()), bytes.size());
    constexpr std::string_view begin = "-----BEGIN ";
    std::size_t at = 0;
    bool pem = false;
    while ((at = text.find(begin, at)) != std::string_view::npos) {
        const std::size_t label_from = at + begin.size();
        const std::size_t label_end = text.find("-----", label_from);
        if (label_end == std::string_view::npos || label_end - label_from > 64) {
            break;
        }
        const std::string label(text.substr(label_from, label_end - label_from));
        const std::string end_line = "-----END " + label + "-----";
        const std::size_t body_from = label_end + 5;
        const std::size_t body_end = text.find(end_line, body_from);
        if (body_end == std::string_view::npos) {
            break;
        }
        pem = true;
        at = body_end + end_line.size();
        if (label == "CERTIFICATE" || label == "X509 CERTIFICATE" || label == "TRUSTED CERTIFICATE") {
            if (out.certificates.size() >= MAX_CERTIFICATES) {
                out.truncated = true;
                break;
            }
            // headers ("Proc-Type: ...") would stop the decode: the Base64 is what follows the last header line
            std::string_view body = text.substr(body_from, body_end - body_from);
            if (body.find(':') != std::string_view::npos) {
                for (const std::string_view blank : {std::string_view("\r\n\r\n"), std::string_view("\n\n")}) {
                    if (const std::size_t found = body.find(blank); found != std::string_view::npos) {
                        body = body.substr(found + blank.size());
                        break;
                    }
                }
            }
            const auto der = base64::decode(body);
            if (der) {
                if (auto c = parse(*der)) {
                    out.certificates.push_back(std::move(*c));
                    continue;
                }
            }
            out.other_blocks.push_back(label + " (can't be read)");
        } else if (const auto der = label == "PKCS7" || label == "CMS" || label == "PKCS #7 SIGNED DATA"
                                        ? base64::decode(text.substr(body_from, body_end - body_from))
                                        : std::nullopt;
                   der && read_pkcs7(*der, out)) {
            continue;
        } else {
            out.other_blocks.push_back(label);
        }
    }
    if (!pem) {
        if (!read_der(bytes, out)) {
            // Base64 alone, without the lines around it
            if (const auto der = base64::decode(text)) {
                (void)read_der(*der, out);
            }
        }
    }
    if (out.certificates.empty()) {
        return std::nullopt;
    }
    return out;
}

std::string to_text(const Decoded& decoded, std::int64_t now) {
    std::string out;
    const std::size_t n = decoded.certificates.size();
    for (std::size_t i = 0; i < n; ++i) {
        const Certificate& c = decoded.certificates[i];
        if (i > 0) {
            out += '\n';
        }
        out += n == 1 ? std::string("Certificate") : "Certificate " + std::to_string(i + 1) + " of " + std::to_string(n);
        out += '\n';
        const auto r = rows(c, now);
        std::size_t w = 0;
        for (const auto& [label, value] : r) {
            w = std::max(w, label.size());
        }
        for (const auto& [label, value] : r) {
            out += "  " + label + std::string(w - label.size() + 2, ' ') + value + "\n";
        }
    }
    if (decoded.truncated) {
        out += "\nOnly the first " + std::to_string(n) + " certificates are shown.\n";
    }
    for (const auto& label : decoded.other_blocks) {
        out += "\nAlso in this file: " + block_name(label) + ".\n";
    }
    return out;
}

std::string to_html(const Decoded& decoded, std::int64_t now) {
    std::string out =
        "<html><head><meta charset=\"utf-8\"><style>"
        "table{border-collapse:collapse;margin:4px 0 12px 0} td{padding:2px 10px 2px 0;vertical-align:top}"
        "td.l{color:gray;white-space:nowrap}"
        "</style></head><body>";
    const std::size_t n = decoded.certificates.size();
    for (std::size_t i = 0; i < n; ++i) {
        const Certificate& c = decoded.certificates[i];
        const std::string cn = common_name(c.subject);
        out += "<h3>";
        if (n > 1) {
            out += std::to_string(i + 1) + ". ";
        }
        out += escape_html(cn.empty() ? to_string(c.subject) : cn) + "</h3><table>";
        for (const auto& [label, value] : rows(c, now)) {
            out += "<tr><td class=\"l\">" + escape_html(label) + "</td><td>" + escape_html(value) + "</td></tr>";
        }
        out += "</table>";
    }
    if (decoded.truncated) {
        out += "<p><i>Only the first " + std::to_string(n) + " certificates are shown.</i></p>";
    }
    for (const auto& label : decoded.other_blocks) {
        out += "<p><i>Also in this file: " + escape_html(block_name(label)) + ".</i></p>";
    }
    out += "</body></html>";
    return out;
}

bool is_certificate_file(std::string_view extension) {
    return extension == "pem" || extension == "crt" || extension == "cer" || extension == "der" ||
           extension == "cert" || extension == "ca-bundle" || extension == "p7b" || extension == "p7c";
}

}  // namespace fileem::x509
