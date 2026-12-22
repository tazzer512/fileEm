#include "core/iwork.h"

#include <algorithm>
#include <bit>
#include <charconv>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <set>
#include <unordered_map>
#include <utility>

#include "core/chars.h"
#include "core/office_xml.h"

namespace fileem::iwork {

namespace {

using office_xml::attr;
using office_xml::escape_html;
using office_xml::lower;
using Span = std::span<const std::uint8_t>;

constexpr std::size_t MAX_OBJECTS = 2'000'000;
constexpr std::size_t MAX_ROWS = 5000;     // of one table
constexpr std::size_t MAX_COLUMNS = 256;
constexpr std::size_t MAX_CELLS = 200'000;  // written in all tables together, empty ones too
constexpr std::size_t MAX_SHEETS = 200;
constexpr std::size_t MAX_TABLES = 1000;

// ---- output ----

constexpr const char* kHead =
    "<html><head><meta charset=\"utf-8\"><style>"
    "table{border-collapse:collapse;margin:6px 0} td,th{border:1px solid gray;padding:3px 6px}"
    "th{font-weight:normal;color:gray}"
    "</style></head><body>";

/// Text for people: control characters and what marks an object's place are left out.
std::string cleaned(std::string_view s, bool one_line) {
    std::string out;
    out.reserve(s.size());
    for (std::size_t i = 0; i < s.size(); ++i) {
        const auto c = static_cast<unsigned char>(s[i]);
        if (c == '\n' || c == '\r') {
            out += one_line ? ' ' : '\n';
        } else if (c >= 0x20 || c == '\t') {
            if (s.compare(i, 3, "\xe2\x80\xa8") == 0 || s.compare(i, 3, "\xe2\x80\xa9") == 0) {  // line, paragraph end
                out += one_line ? ' ' : '\n';
                i += 2;
            } else if (s.compare(i, 3, "\xef\xbf\xbc") == 0) {
                i += 2;
            } else {
                out += s[i];
            }
        }
    }
    return out;
}

/// One table: the filled cells by row and column.
struct Table {
    std::string name;
    std::map<std::size_t, std::map<std::size_t, std::string>> rows;
    bool cut = false;  // had more rows or columns

    void set(std::size_t row, std::size_t column, std::string value) {
        if (value.empty()) {
            return;
        }
        if (row >= MAX_ROWS || column >= MAX_COLUMNS) {
            cut = true;
            return;
        }
        rows[row][column] = std::move(value);
    }
};

std::string column_name(std::size_t col) {
    std::string s;
    for (++col; col > 0; col = (col - 1) / 26) {
        s.insert(s.begin(), static_cast<char>('A' + (col - 1) % 26));
    }
    return s;
}

struct Out {
    std::string html = kHead;
    std::string text;
    bool truncated = false;
    std::size_t cells = 0;

    bool full() {
        if (text.size() >= docx::MAX_TEXT_BYTES || cells >= MAX_CELLS) {
            truncated = true;
        }
        return truncated;
    }

    void heading(int level, const std::string& s) {
        const std::string h = "h" + std::to_string(level) + ">";
        html += "<" + h;
        escape_html(html, s);
        html += "</" + h;
        text += s;
        text += '\n';
    }

    /// `numbered`: with column letters and row numbers, as a spreadsheet shows.
    void table(const Table& t, bool numbered) {
        truncated = truncated || t.cut;
        std::size_t width = 0;
        for (const auto& [row, cells_of] : t.rows) {
            width = std::max(width, cells_of.empty() ? 0 : cells_of.rbegin()->first + 1);
        }
        if (width == 0) {
            if (numbered) {
                html += "<p><i>(empty)</i></p>";
                text += "(empty)\n";
            }
            return;
        }
        html += "<table>";
        if (numbered) {
            html += "<tr><th></th>";
            for (std::size_t c = 0; c < width; ++c) {
                html += "<th>" + column_name(c) + "</th>";
            }
            html += "</tr>";
        }
        for (const auto& [row, cells_of] : t.rows) {
            cells += width;
            if (text.size() >= docx::MAX_TEXT_BYTES || cells >= MAX_CELLS) {
                truncated = true;
                break;
            }
            html += numbered ? "<tr><th>" + std::to_string(row + 1) + "</th>" : "<tr>";
            std::string line;
            for (std::size_t c = 0; c < width; ++c) {
                const auto it = cells_of.find(c);
                html += "<td>";
                line += c > 0 ? "\t" : "";
                if (it != cells_of.end()) {
                    escape_html(html, it->second);
                    line += it->second;
                }
                html += "</td>";
            }
            line.erase(line.find_last_not_of('\t') + 1);
            html += "</tr>";
            text += line;
            text += '\n';
        }
        html += "</table>";
    }

    docx::Document done() {
        html += "</body></html>";
        return {std::move(html), std::move(text), truncated};
    }
};

/// 0 for "Title", 1 to 6 for "Heading ..."; -1 for the other paragraph styles. The names are those of the English
/// program; a document made in another language keeps its headings as plain paragraphs.
int heading_level(const std::string& style) {
    const std::string s = lower(style);
    if (s == "title") {
        return 0;
    }
    if (s == "subtitle") {
        return 2;
    }
    if (s.starts_with("heading")) {
        for (const char c : s) {
            if (c >= '1' && c <= '9') {
                return std::min(c - '0', 6);
            }
        }
        return 1;
    }
    return -1;
}

std::string number_text(double v, int decimals, bool grouped) {
    if (!std::isfinite(v) || std::abs(v) > 1e300) {
        return std::isnan(v) ? "NaN" : v > 0 ? "∞" : "-∞";
    }
    char b[400];
    if (decimals < 0) {
        std::snprintf(b, sizeof b, "%.15g", v);
    } else {
        std::snprintf(b, sizeof b, "%.*f", std::min(decimals, 30), v);
    }
    std::string s = b;
    std::replace(s.begin(), s.end(), ',', '.');  // a comma-decimal locale
    if (grouped && s.find('e') == std::string::npos) {
        const std::size_t first = s[0] == '-' ? 1 : 0;
        std::size_t at = std::min(s.find('.'), s.size());
        while (at > first + 3) {
            at -= 3;
            s.insert(at, ",");
        }
    }
    return s;
}

/// Seconds since 2001-01-01 (Apple's zero) as a date, with the time when it isn't midnight.
std::string date_text(double seconds) {
    if (!std::isfinite(seconds) || std::abs(seconds) > 2e11) {  // some 6,000 years
        return {};
    }
    using namespace std::chrono;
    const sys_seconds t = sys_days{year{2001} / January / 1} + std::chrono::seconds(static_cast<std::int64_t>(std::floor(seconds)));
    const sys_days day = floor<days>(t);
    const year_month_day d(day);
    const hh_mm_ss time(t - day);
    char b[80];
    std::snprintf(b, sizeof b, "%04d-%02u-%02u", static_cast<int>(d.year()), static_cast<unsigned>(d.month()),
                  static_cast<unsigned>(d.day()));
    std::string out = b;
    if (t != day) {
        std::snprintf(b, sizeof b, " %02d:%02d", static_cast<int>(time.hours().count()), static_cast<int>(time.minutes().count()));
        out += b;
        if (time.seconds().count() != 0) {
            std::snprintf(b, sizeof b, ":%02d", static_cast<int>(time.seconds().count()));
            out += b;
        }
    }
    return out;
}

std::string duration_text(double seconds) {
    if (!std::isfinite(seconds) || std::abs(seconds) > 1e15) {
        return {};
    }
    std::string out = seconds < 0 ? "-" : "";
    seconds = std::abs(seconds);
    auto whole = static_cast<std::int64_t>(seconds);
    const double rest = seconds - static_cast<double>(whole);
    bool any = false;
    for (const auto& [unit, name] : {std::pair{std::int64_t{604800}, "w"}, {std::int64_t{86400}, "d"},
                                     {std::int64_t{3600}, "h"}, {std::int64_t{60}, "m"}}) {
        if (whole >= unit) {
            out += (any ? " " : "") + std::to_string(whole / unit) + name;
            whole %= unit;
            any = true;
        }
    }
    if (whole != 0 || rest >= 0.0005 || !any) {
        out += (any ? " " : "") + number_text(std::round((static_cast<double>(whole) + rest) * 1000) / 1000, -1, false) + "s";
    }
    return out;
}

// ---- protobuf ----

std::uint64_t little(Span b, std::size_t at, std::size_t n) {
    std::uint64_t v = 0;
    for (std::size_t i = 0; i < n && at + i < b.size(); ++i) {
        v |= std::uint64_t{b[at + i]} << (8 * i);
    }
    return v;
}

bool varint(Span b, std::size_t& at, std::uint64_t& v) {
    v = 0;
    for (int shift = 0; shift < 64 && at < b.size(); shift += 7) {
        const std::uint8_t c = b[at++];
        v |= std::uint64_t{c & 0x7Fu} << shift;
        if (c < 0x80) {
            return true;
        }
    }
    return false;
}

/// The fields of a message, one after another; a damaged rest ends it.
class Fields {
public:
    explicit Fields(Span b) : b_(b) {}
    int number = 0;
    std::uint64_t value = 0;  // numbers, and the bits of fixed ones
    Span bytes;               // messages and strings

    bool next() {
        std::uint64_t key = 0;
        if (at_ >= b_.size() || !varint(b_, at_, key) || key >> 3 == 0 || key >> 3 > 1'000'000'000) {
            return false;
        }
        number = static_cast<int>(key >> 3);
        value = 0;
        bytes = {};
        std::uint64_t length = 0;
        switch (key & 7) {
            case 0: return varint(b_, at_, value);
            case 1: length = 8; break;
            case 5: length = 4; break;
            case 2:
                if (!varint(b_, at_, length)) {
                    return false;
                }
                break;
            default: return false;
        }
        if (length > b_.size() - at_) {
            return false;
        }
        bytes = b_.subspan(at_, static_cast<std::size_t>(length));
        if ((key & 7) != 2) {
            value = little(bytes, 0, bytes.size());
        }
        at_ += static_cast<std::size_t>(length);
        return true;
    }

private:
    Span b_;
    std::size_t at_ = 0;
};

Span message(Span b, int number) {
    for (Fields f(b); f.next();) {
        if (f.number == number) {
            return f.bytes;
        }
    }
    return {};
}

std::optional<std::uint64_t> value(Span b, int number) {
    for (Fields f(b); f.next();) {
        if (f.number == number) {
            return f.value;
        }
    }
    return std::nullopt;
}

std::string string(Span b) {
    return {b.begin(), b.end()};
}

/// The object a TSP.Reference field names; 0: none.
std::uint64_t reference(Span b, int number) {
    return value(message(b, number), 1).value_or(0);
}

// ---- the objects of the .iwa parts ----

enum Type : std::uint32_t {
    kNumbersDocument = 1,  // (in Numbers; another in Pages)
    kSheet = 2,
    kStorage = 2001,
    kDrawableAttachment = 2003,
    kStorage2 = 2005,
    kCharacterStyle = 2021,
    kParagraphStyle = 2022,
    kListStyle = 2023,
    kImage = 3005,
    kMovie = 3007,
    kGroup = 3008,
    kTableInfo = 6000,
    kTableModel = 6001,
    kTile = 6002,
    kDataList = 6005,
    kTableInfoInText = 6007,
    kDataListSegment = 6011,
    kRichTextPayload = 6218,
};

struct Object {
    std::uint64_t id = 0;
    std::uint32_t type = 0;
    Span data;
};

struct Format {
    std::uint32_t type = 0;
    int decimals = -1;
    std::string currency;
    bool grouped = false;
};

class Archive {
public:
    explicit Archive(const Parts& parts) {
        std::size_t left = MAX_UNPACKED_BYTES;
        for (const auto& [name, bytes] : parts) {
            if (!name.ends_with(".iwa")) {
                continue;
            }
            if (auto b = unpack(bytes, left)) {
                left -= b->size();
                buffers_.push_back(std::move(*b));
                add(buffers_.back());
            }
        }
    }

    const std::vector<Object>& objects() const { return objects_; }
    /// The object's bytes when it is of one of `types`, else empty.
    const Object* find(std::uint64_t id) const {
        const auto it = by_id_.find(id);
        return it == by_id_.end() ? nullptr : &objects_[it->second];
    }
    Span get(std::uint64_t id, std::uint32_t type) const {
        const Object* o = find(id);
        return o != nullptr && o->type == type ? o->data : Span();
    }
    Span storage(std::uint64_t id) const {
        const Span s = get(id, kStorage);
        return s.empty() ? get(id, kStorage2) : s;
    }

private:
    void add(Span b) {
        std::size_t at = 0;
        while (at < b.size() && objects_.size() < MAX_OBJECTS) {
            std::uint64_t length = 0;
            if (!varint(b, at, length) || length > b.size() - at) {
                return;
            }
            const Span info = b.subspan(at, static_cast<std::size_t>(length));
            at += static_cast<std::size_t>(length);
            const std::uint64_t id = value(info, 1).value_or(0);
            bool first = true;
            for (Fields f(info); f.next();) {
                if (f.number != 2) {
                    continue;
                }
                const auto type = value(f.bytes, 1).value_or(0);
                const auto size = value(f.bytes, 3).value_or(0);
                if (size > b.size() - at) {
                    return;
                }
                if (first) {  // further messages change an earlier one
                    by_id_.emplace(id, objects_.size());
                    objects_.push_back({id, static_cast<std::uint32_t>(type), b.subspan(at, static_cast<std::size_t>(size))});
                    first = false;
                }
                at += static_cast<std::size_t>(size);
            }
        }
    }

    std::vector<Bytes> buffers_;  // moved when it grows, their bytes stay
    std::vector<Object> objects_;
    std::unordered_map<std::uint64_t, std::size_t> by_id_;
};

std::string storage_text(Span storage) {
    std::string out;
    for (Fields f(storage); f.next();) {
        if (f.number == 3) {
            out += string(f.bytes);
        }
    }
    return out;
}

// ---- tables ----

class Tables {
public:
    explicit Tables(const Archive& a) : a_(a) {}

    /// The table a drawable shows: a TableInfoArchive, or the one Pages wraps it in.
    std::optional<Table> of_drawable(const Object& o) {
        Span info = o.data;
        if (o.type == kTableInfoInText) {
            info = message(info, 1);
        } else if (o.type != kTableInfo) {
            return std::nullopt;
        }
        const Span model = a_.get(reference(info, 2), kTableModel);
        if (model.empty() || ++made_ > MAX_TABLES) {
            return std::nullopt;
        }
        return read(model);
    }

private:
    struct Lists {
        std::unordered_map<std::uint32_t, std::string> strings;
        std::unordered_map<std::uint32_t, std::string> rich;
        std::unordered_map<std::uint32_t, Format> formats;
    };

    /// `f(key, entry)` for each entry of a data list, the ones in its segments too.
    template <class F>
    void entries(std::uint64_t list, const F& f) {
        const Span data = a_.get(list, kDataList);
        const auto each = [&](Span of) {
            if (!spend(of)) {
                return;
            }
            for (Fields e(of); e.next();) {
                if (e.number == 3) {
                    f(static_cast<std::uint32_t>(value(e.bytes, 1).value_or(0)), e.bytes);
                }
            }
        };
        each(data);
        for (Fields e(data); e.next();) {
            if (e.number == 4) {
                each(a_.get(value(e.bytes, 1).value_or(0), kDataListSegment));
            }
        }
    }

    /// A damaged file can name the same object any number of times: all that is read together is bounded.
    bool spend(Span what) {
        const std::size_t cost = what.size() + 16;
        if (cost > left_) {
            left_ = 0;
            return false;
        }
        left_ -= cost;
        return true;
    }

    Table read(Span model) {
        Table t;
        t.name = cleaned(string(message(model, 8)), true);
        const Span store = message(model, 4);
        Lists lists;
        entries(reference(store, 4), [&](std::uint32_t key, Span e) { lists.strings[key] = cleaned(string(message(e, 3)), true); });
        entries(reference(store, 17), [&](std::uint32_t key, Span e) {
            const Span payload = a_.get(reference(e, 9), kRichTextPayload);
            if (const Span storage = a_.storage(reference(payload, 1)); spend(storage)) {
                lists.rich[key] = cleaned(storage_text(storage), true);
            }
        });
        entries(reference(store, 22), [&](std::uint32_t key, Span e) {
            const Span s = message(e, 6);
            Format f;
            f.type = static_cast<std::uint32_t>(value(s, 1).value_or(0));
            const auto decimals = value(s, 2).value_or(253);
            f.decimals = decimals <= 30 ? static_cast<int>(decimals) : -1;  // 253: as many as it needs
            f.currency = cleaned(string(message(s, 3)), true);
            f.grouped = value(s, 5).value_or(0) != 0;
            lists.formats[key] = std::move(f);
        });
        const Span tiles = message(store, 3);
        const std::uint64_t per_tile = std::clamp<std::uint64_t>(value(tiles, 2).value_or(256), 1, 65536);
        for (Fields f(tiles); f.next();) {
            if (f.number != 1) {
                continue;
            }
            const std::uint64_t first = value(f.bytes, 1).value_or(0) * per_tile;
            const Span tile = a_.get(reference(f.bytes, 2), kTile);
            if (!spend(tile)) {
                t.cut = true;
                break;
            }
            for (Fields r(tile); r.next();) {
                if (r.number == 5 && first < 100'000'000) {
                    row(t, lists, static_cast<std::size_t>(first), r.bytes);
                }
            }
        }
        return t;
    }

    static void row(Table& t, const Lists& lists, std::size_t first, Span info) {
        Span cells = message(info, 6), offsets = message(info, 7);
        const bool old = cells.empty();
        if (old) {
            cells = message(info, 3);
            offsets = message(info, 4);
        }
        const std::size_t unit = !old && value(info, 8).value_or(0) != 0 ? 4 : 1;
        const std::size_t index = first + static_cast<std::size_t>(std::min<std::uint64_t>(value(info, 1).value_or(0), 65536));
        for (std::size_t c = 0; c * 2 + 1 < offsets.size(); ++c) {
            const auto at = static_cast<std::size_t>(little(offsets, c * 2, 2));
            if (at != 0xFFFF && at * unit < cells.size()) {
                const Span b = cells.subspan(at * unit);
                t.set(index, c, old || b[0] < 5 ? old_cell(b, lists) : cell(b, lists));
            }
        }
    }

    static std::string text_of(std::uint8_t type, const Lists& lists, std::uint32_t string_id, std::uint32_t rich_id, double number,
                               double seconds, const Format* format) {
        const auto lookup = [](const auto& map, std::uint32_t key) {
            const auto it = map.find(key);
            return it == map.end() ? std::string() : it->second;
        };
        switch (type) {
            case 2:
            case 10: {
                if (format == nullptr) {
                    return number_text(number, -1, false);
                }
                if (format->type == 258) {
                    return number_text(number * 100, format->decimals, format->grouped) + "%";
                }
                std::string s = number_text(number, format->decimals, format->grouped);
                if (format->type == 257 && !format->currency.empty()) {
                    s = format->currency + " " + s;
                }
                return s;
            }
            case 3: return lookup(lists.strings, string_id);
            case 5: return date_text(seconds);
            case 6: return number > 0 ? "TRUE" : "FALSE";
            case 7: return duration_text(number);
            case 8: return "#ERROR";
            case 9: {
                std::string s = lookup(lists.rich, rich_id);
                return s.empty() ? lookup(lists.strings, string_id) : s;
            }
            default: return {};
        }
    }

    /// Since 2018 (storage version 5): the flags say which values follow the 12 bytes of head.
    static std::string cell(Span b, const Lists& lists) {
        if (b.size() < 12) {
            return {};
        }
        const auto flags = static_cast<std::uint32_t>(little(b, 8, 4));
        std::size_t at = 12;
        double number = 0, seconds = 0;
        std::uint32_t string_id = 0, rich_id = 0;
        if ((flags & 1) != 0) {
            // decimal128: 113 bits of digits, a power of ten, the sign
            if (b.size() >= at + 16) {
                const int power = (((b[at + 15] & 0x7F) << 7) | (b[at + 14] >> 1)) - 0x1820;
                double digits = b[at + 14] & 1;
                for (std::size_t i = 14; i-- > 0;) {
                    digits = digits * 256 + b[at + i];
                }
                // dividing by a power of ten is exact to the last digit, multiplying by 0.01 isn't
                number = power < 0 ? digits / std::pow(10.0, -power) : digits * std::pow(10.0, power);
                number = (b[at + 15] & 0x80) != 0 ? -number : number;
            }
            at += 16;
        }
        if ((flags & 2) != 0) {
            number = std::bit_cast<double>(little(b, at, 8));
            at += 8;
        }
        if ((flags & 4) != 0) {
            seconds = std::bit_cast<double>(little(b, at, 8));
            at += 8;
        }
        const Format* format = nullptr;
        for (std::uint32_t bit = 8; bit <= 0x4000; bit <<= 1) {
            if ((flags & bit) == 0) {
                continue;
            }
            const auto id = static_cast<std::uint32_t>(little(b, at, 4));
            at += 4;
            if (bit == 8) {
                string_id = id;
            } else if (bit == 0x10) {
                rich_id = id;
            } else if (bit >= 0x2000) {
                if (const auto it = lists.formats.find(id); it != lists.formats.end()) {
                    format = &it->second;
                }
            }
        }
        return text_of(b[1], lists, string_id, rich_id, number, seconds, format);
    }

    /// Before that (versions 1 to 4).
    static std::string old_cell(Span b, const Lists& lists) {
        if (b.size() < 12) {
            return {};
        }
        const bool later = b[0] > 1;
        const auto flags = static_cast<std::uint32_t>(little(b, 4, 4));
        std::size_t at = (later ? 12u : 8u) + static_cast<std::size_t>(std::popcount(flags & (later ? 0x0D8Eu : 0x018Eu))) * 4;
        double number = 0, seconds = 0;
        std::uint32_t string_id = 0, rich_id = 0;
        if ((flags & 0x200) != 0) {
            rich_id = static_cast<std::uint32_t>(little(b, at, 4));
            at += 4;
        }
        at += static_cast<std::size_t>(std::popcount(flags & (later ? 0x3000u : 0x1000u))) * 4;
        if ((flags & 0x10) != 0) {
            string_id = static_cast<std::uint32_t>(little(b, at, 4));
            at += 4;
        }
        if ((flags & 0x20) != 0) {
            number = std::bit_cast<double>(little(b, at, 8));
            at += 8;
        }
        if ((flags & 0x40) != 0) {
            seconds = std::bit_cast<double>(little(b, at, 8));
        }
        return text_of(b[1], lists, string_id, rich_id, number, seconds, nullptr);
    }

    const Archive& a_;
    std::size_t made_ = 0;
    std::size_t left_ = MAX_UNPACKED_BYTES;
};

// ---- text with its styles ----

/// An attribute table of a text: from a character on (counted in UTF-16 units), which object holds.
struct Run {
    std::uint64_t from = 0;
    std::uint64_t object = 0;
};

std::vector<Run> runs(Span storage, int field) {
    std::vector<Run> out;
    for (Fields f(message(storage, field)); f.next();) {
        if (f.number == 1) {
            out.push_back({value(f.bytes, 1).value_or(0), reference(f.bytes, 2)});
        }
    }
    std::stable_sort(out.begin(), out.end(), [](const Run& a, const Run& b) { return a.from < b.from; });
    return out;
}

/// Walks a table along with the text.
class Along {
public:
    explicit Along(std::vector<Run> r) : runs_(std::move(r)) {}
    /// What holds at `at` (which never goes back); `keep`: an entry without an object changes nothing.
    std::uint64_t at(std::uint64_t at, bool keep = false) {
        while (i_ < runs_.size() && runs_[i_].from <= at) {
            now_ = runs_[i_].object != 0 || !keep ? runs_[i_].object : now_;
            ++i_;
        }
        return now_;
    }
    /// The object that stands at exactly `at`.
    std::uint64_t exactly(std::uint64_t at) {
        while (i_ < runs_.size() && runs_[i_].from < at) {
            ++i_;
        }
        return i_ < runs_.size() && runs_[i_].from == at ? runs_[i_].object : 0;
    }

private:
    std::vector<Run> runs_;
    std::size_t i_ = 0;
    std::uint64_t now_ = 0;
};

class Text {
public:
    Text(const Archive& a, Tables& tables, Out& out) : a_(a), tables_(tables), out_(out) {}

    void add(Span storage) {
        const std::string text = storage_text(storage);
        Along paragraph(runs(storage, 5)), list(runs(storage, 7)), character(runs(storage, 8)), attached(runs(storage, 9)),
            deleted(runs(storage, 22));
        std::vector<Run> levels;
        for (Fields f(message(storage, 6)); f.next();) {
            if (f.number == 1) {
                levels.push_back({value(f.bytes, 1).value_or(0), value(f.bytes, 2).value_or(0)});
            }
        }
        Along level(std::move(levels));
        std::uint64_t unit = 0;  // UTF-16 units so far
        bool starts = true;
        for (std::size_t i = 0; i < text.size() && !out_.full();) {
            const auto c = static_cast<unsigned char>(text[i]);
            const std::size_t n = std::min<std::size_t>(c < 0x80 ? 1 : c < 0xE0 ? 2 : c < 0xF0 ? 3 : 4, text.size() - i);
            const std::string_view ch(text.data() + i, n);
            if (starts) {
                starts = false;
                heading_ = heading(paragraph.at(unit, true));
                const std::uint64_t in = std::min<std::uint64_t>(level.at(unit), 8);
                begin_list(list.at(unit, true), static_cast<std::size_t>(in));
            }
            const bool gone = deleted.at(unit) != 0;
            const std::uint64_t style = character.at(unit);
            if (c == '\n' || c == 4 || c == 5 || c == 6 || ch == "\xe2\x80\xa9") {  // ends of paragraph, section, page, column
                end();
                starts = true;
            } else if (gone) {
                // deleted, the change not yet accepted
            } else if (ch == "\xef\xbf\xbc") {
                object(attached.exactly(unit));
            } else if (ch == "\xe2\x80\xa8") {
                flush();
                html_ += "<br>";
                plain_ += '\n';
            } else if (c >= 0x20 || c == '\t') {
                if (style != style_) {
                    flush();
                    style_ = style;
                }
                run_ += ch;
            }
            unit += n == 4 ? 2 : 1;
            i += n;
        }
        end();
        counters_.clear();
    }

private:
    struct Look {
        bool bold = false, italic = false;
    };

    /// A style and what it is based on, nearest first; at most ten.
    template <class F>
    void chain(std::uint64_t id, std::uint32_t type, const F& f) {
        for (int i = 0; i < 10 && id != 0; ++i) {
            const Span s = a_.get(id, type);
            if (s.empty() || f(s, message(s, 1))) {
                return;
            }
            id = reference(message(s, 1), 3);
        }
    }

    int heading(std::uint64_t style) {
        const auto [it, fresh] = headings_.try_emplace(style, -1);
        if (fresh) {
            chain(style, kParagraphStyle, [&](Span, Span base) {
                const std::string name = string(message(base, 1));
                it->second = heading_level(name);
                return !name.empty();  // one without a name is a named one with changes
            });
        }
        return it->second;
    }

    Look look(std::uint64_t style) {
        const auto [it, fresh] = looks_.try_emplace(style);
        if (fresh) {
            std::optional<bool> bold, italic;
            chain(style, kCharacterStyle, [&](Span s, Span) {
                const Span p = message(s, 11);
                if (const auto v = value(p, 1); v && !bold) {
                    bold = *v != 0;
                }
                if (const auto v = value(p, 2); v && !italic) {
                    italic = *v != 0;
                }
                return bold && italic;
            });
            it->second = {bold.value_or(false), italic.value_or(false)};
        }
        return it->second;
    }

    /// The marker of a list paragraph: "•", or its number.
    void begin_list(std::uint64_t style, std::size_t level) {
        marker_.clear();
        level_ = level;
        std::uint64_t kind = 0;
        chain(style, kListStyle, [&](Span s, Span) {
            std::size_t i = 0;
            bool any = false;
            for (Fields f(s); f.next();) {
                if (f.number == 11) {
                    any = true;
                    if (i++ == level) {
                        kind = f.value;
                    }
                }
            }
            return any;
        });
        if (kind == 3) {
            counters_.resize(level + 1);
            marker_ = std::to_string(++counters_[level]) + ".";
            return;
        }
        counters_.resize(std::min(counters_.size(), kind == 0 ? 0 : level));
        marker_ = kind == 1 || kind == 2 ? "•" : "";
    }

    void object(std::uint64_t attachment) {
        const Object* o = a_.find(attachment);
        if (o == nullptr || o->type != kDrawableAttachment) {
            return;  // a page number, a footnote's mark
        }
        o = a_.find(reference(o->data, 1));
        if (o == nullptr) {
            return;
        }
        if (o->type == kImage || o->type == kMovie) {
            flush();
            html_ += o->type == kImage ? "<i>[picture]</i>" : "<i>[video]</i>";
            plain_ += o->type == kImage ? "[picture]" : "[video]";
        } else if (const auto t = tables_.of_drawable(*o)) {
            if (!run_.empty() || !html_.empty()) {
                end();  // what stands before it in its paragraph
            }
            out_.table(*t, false);
            table_ = true;
        }
    }

    void flush() {
        if (run_.empty()) {
            return;
        }
        const Look l = look(style_);
        html_ += l.bold ? "<b>" : "";
        html_ += l.italic ? "<i>" : "";
        escape_html(html_, run_);
        html_ += l.italic ? "</i>" : "";
        html_ += l.bold ? "</b>" : "";
        plain_ += run_;
        run_.clear();
    }

    void end() {
        flush();
        if (plain_.find_first_not_of(" \t\n") != std::string::npos) {
            if (heading_ >= 0) {
                const std::string h = "h" + std::to_string(std::max(1, heading_)) + ">";
                out_.html += "<" + h + html_ + "</" + h;
                out_.text += plain_;
            } else {
                out_.html += marker_.empty() ? "<p>" : "<p style=\"margin:0 0 0 " + std::to_string(20 * (level_ + 1)) + "px\">" + marker_ + " ";
                out_.html += html_ + "</p>";
                out_.text += marker_.empty() ? "" : std::string(level_ * 2, ' ') + marker_ + " ";
                out_.text += plain_;
            }
            out_.text += '\n';
        } else if (!table_ && !out_.text.empty() && !out_.text.ends_with("\n\n")) {
            out_.text += '\n';  // one empty line for any number of them
        }
        html_.clear();
        plain_.clear();
        table_ = false;
    }

    const Archive& a_;
    Tables& tables_;
    Out& out_;
    std::unordered_map<std::uint64_t, int> headings_;
    std::unordered_map<std::uint64_t, Look> looks_;
    std::vector<std::uint64_t> counters_;
    std::string marker_, html_, plain_, run_;
    std::size_t level_ = 0;
    std::uint64_t style_ = 0;
    int heading_ = -1;
    bool table_ = false;  // the paragraph held a table: its end isn't an empty line
};

bool blank(const std::string& s) {
    return s.find_first_not_of(" \t\n") == std::string::npos;
}

std::optional<docx::Document> modern_pages(const Archive& a) {
    Out out;
    Tables tables(a);
    Text text(a, tables, out);
    // the running text, then what stands in text boxes (all there is in a page layout document)
    for (const std::uint64_t kind : {0u, 3u}) {
        for (const Object& o : a.objects()) {
            if ((o.type == kStorage || o.type == kStorage2) && value(o.data, 1).value_or(3) == kind && !blank(storage_text(o.data)) &&
                !out.full()) {
                text.add(o.data);
            }
        }
    }
    return blank(out.text) ? std::nullopt : std::optional(out.done());
}

std::optional<docx::Document> modern_numbers(const Archive& a) {
    const Object* document = a.find(1);  // the root object
    if (document == nullptr || document->type != kNumbersDocument) {
        return std::nullopt;
    }
    Out out;
    Tables tables(a);
    std::size_t sheets = 0;
    std::set<std::uint64_t> seen;  // an object named twice (or in itself) is shown once
    for (Fields f(document->data); f.next();) {
        if (f.number != 1 || out.full()) {
            continue;
        }
        const std::uint64_t id = value(f.bytes, 1).value_or(0);
        const Span sheet = a.get(id, kSheet);
        if (sheet.empty() || !seen.insert(id).second) {
            continue;
        }
        if (++sheets > MAX_SHEETS) {
            out.truncated = true;
            break;
        }
        out.text += out.text.empty() ? "" : "\n";
        out.heading(2, cleaned(string(message(sheet, 1)), true));
        // its tables, also the ones in groups
        std::vector<std::uint64_t> todo;
        const auto push = [&](Span of, int field) {
            const std::size_t from = todo.size();
            for (Fields d(of); d.next();) {
                if (d.number == field) {
                    todo.push_back(value(d.bytes, 1).value_or(0));
                }
            }
            std::reverse(todo.begin() + static_cast<std::ptrdiff_t>(from), todo.end());
        };
        push(sheet, 2);
        while (!todo.empty() && !out.full()) {
            const std::uint64_t drawable = todo.back();
            todo.pop_back();
            const Object* o = a.find(drawable);
            if (o == nullptr || !seen.insert(drawable).second) {
                continue;
            }
            if (o->type == kGroup) {
                push(o->data, 2);
            } else if (const auto t = tables.of_drawable(*o)) {
                out.heading(4, t->name);
                out.table(*t, true);
            }
        }
    }
    return sheets == 0 ? std::nullopt : std::optional(out.done());
}

// ---- iWork '09: index.xml ----

using office_xml::Reader;
using office_xml::Token;

double number_attr(const Token& t, std::string_view name) {
    const auto s = attr(t.attrs, name);
    double v = 0;
    if (s) {
        chars::from_chars(s->data(), s->data() + s->size(), v);
    }
    return v;
}

/// Reads a cell's value out of the elements in it, one at a time.
std::string old_value(const Token& t, const std::unordered_map<std::string, std::string>& texts) {
    if (t.name == "ct") {
        return cleaned(attr(t.attrs, "s").value_or(""), true);
    }
    if ((t.name == "n" || t.name == "rn" || t.name == "sl" || t.name == "st") && attr(t.attrs, "v")) {
        return number_text(number_attr(t, "v"), -1, false);
    }
    if (t.name == "d" || t.name == "rd") {
        return attr(t.attrs, "cell-date") ? date_text(number_attr(t, "cell-date")) : std::string();
    }
    if (t.name == "du" || t.name == "rdu") {
        return attr(t.attrs, "du") ? duration_text(number_attr(t, "du")) : std::string();
    }
    if (t.name == "cb" || t.name == "b" || t.name == "rb") {
        return attr(t.attrs, "v").value_or("0") == "1" ? "TRUE" : "FALSE";
    }
    if (t.name == "proxied-cell-ref") {  // the chosen one of a pop-up menu
        const auto it = texts.find(attr(t.attrs, "IDREF").value_or(""));
        return it == texts.end() ? std::string() : it->second;
    }
    return {};
}

std::optional<docx::Document> old_numbers(std::string_view xml) {
    Out out;
    std::unordered_map<std::string, std::string> texts;  // text cells by id
    std::optional<Table> table;
    bool in_sheet = false;  // the template's example tables stand outside
    bool in_cells = false, in_text = false;
    int depth = 0;  // of elements in the cells' list
    std::int64_t row = 0, column = 0;
    std::string cell, cell_id, rich;
    std::size_t sheets = 0, tables = 0;
    const auto finish_cell = [&] {
        if (cell.empty()) {
            cell = cleaned(rich, true);
        }
        if (!cell_id.empty() && texts.size() < 100'000) {
            texts[cell_id] = cell;
        }
        if (table && row >= 0 && column >= 0) {
            table->set(static_cast<std::size_t>(row), static_cast<std::size_t>(column), std::move(cell));
        }
        cell.clear();
        rich.clear();
    };
    Reader r(xml);
    for (Token t = r.next(); t.type != Token::Type::End && !out.full(); t = r.next()) {
        if (t.type == Token::Type::Text) {
            if (in_text) {
                rich += office_xml::decode(t.text);
            }
            continue;
        }
        if (t.type == Token::Type::Open) {
            if (t.name == "workspace") {
                if (++sheets > MAX_SHEETS) {
                    out.truncated = true;
                    break;
                }
                in_sheet = !t.empty;
                out.text += out.text.empty() ? "" : "\n";
                out.heading(2, cleaned(attr(t.attrs, "workspace-name").value_or("Sheet"), true));
            } else if (t.name == "tabular-model" && in_sheet && !in_cells) {
                if (++tables > MAX_TABLES) {
                    out.truncated = true;
                    break;
                }
                table = Table{cleaned(attr(t.attrs, "name").value_or(""), true), {}, false};
            } else if (t.name == "datasource" && table && !in_cells && !t.empty) {
                in_cells = true;
                depth = 0;
                row = column = 0;
            } else if (in_cells) {
                if (depth == 0) {
                    // "ct": how far from the last cell, rows * 256 + columns (which may be less than 0); 1 when left out
                    std::int64_t step = 1;
                    if (const auto ct = attr(t.attrs, "ct")) {
                        (void)std::from_chars(ct->data(), ct->data() + ct->size(), step);
                    }
                    step = std::clamp<std::int64_t>(step, -(1 << 24), 1 << 24);
                    const std::int64_t down = (step + 128) >> 8;
                    row = std::clamp<std::int64_t>(row + down, -1, 1 << 24);
                    column = std::clamp<std::int64_t>(column + step - down * 256, -1, 1 << 24);
                    cell = old_value(t, texts);
                    cell_id = t.name == "t" ? attr(t.attrs, "ID").value_or("") : "";
                    if (t.empty) {
                        finish_cell();
                    }
                } else if (std::string v = old_value(t, texts); !v.empty()) {
                    cell = std::move(v);
                } else if (t.name == "p" && !t.empty) {
                    in_text = true;
                    rich += rich.empty() ? "" : " ";
                }
                depth += t.empty ? 0 : 1;
            }
            continue;
        }
        if (t.name == "workspace") {
            in_sheet = false;
        }
        if (in_cells) {
            if (depth == 0) {
                in_cells = false;  // </datasource>
                out.heading(4, table->name);
                out.table(*table, true);
                table.reset();
                continue;
            }
            in_text = in_text && t.name != "p";
            if (--depth == 0) {
                finish_cell();
            }
        }
    }
    return sheets == 0 ? std::nullopt : std::optional(out.done());
}

std::optional<docx::Document> old_pages(std::string_view xml) {
    Out out;
    std::map<std::string, std::pair<std::string, std::string>> styles;  // id -> name, parent
    const auto level_of = [&](std::string id) {
        for (int i = 0; i < 10; ++i) {
            const auto it = styles.find(id);
            if (it == styles.end()) {
                return -1;
            }
            if (!it->second.first.empty()) {
                return heading_level(it->second.first);
            }
            id = it->second.second;
        }
        return -1;
    };
    int prototypes = 0;       // in the template's example pages
    int body = 0;             // open elements in a body text; 0: none
    int footnotes = 0;        // `body` where the footnotes began, which stand before the text; 0: not in them
    bool in_paragraph = false;
    int level = -1;
    std::string paragraph;
    Reader r(xml);
    for (Token t = r.next(); t.type != Token::Type::End && !out.full(); t = r.next()) {
        if (t.type == Token::Type::Text) {
            if (in_paragraph) {
                paragraph += office_xml::decode(t.text);
            }
        } else if (t.type == Token::Type::Open) {
            if (t.name == "paragraphstyle") {
                const std::string id = attr(t.attrs, "ident").value_or(attr(t.attrs, "ID").value_or(""));
                if (styles.size() < 100'000) {
                    std::pair<std::string, std::string> style{attr(t.attrs, "name").value_or(""),
                                                              attr(t.attrs, "parent-ident").value_or("")};
                    if (const auto own = attr(t.attrs, "ID")) {
                        styles.try_emplace(*own, style);
                    }
                    styles.try_emplace(id, std::move(style));
                }
            } else if ((t.name == "section-prototypes" || t.name == "prototype") && !t.empty) {
                ++prototypes;
            } else if (t.name == "text-storage" && body == 0 && prototypes == 0 && !t.empty) {
                const std::string kind = attr(t.attrs, "kind").value_or("");
                body = kind == "body" || kind == "textbox" ? 1 : 0;
            } else if (body > 0) {
                if (t.name == "footnotes" && footnotes == 0 && !t.empty) {
                    footnotes = body;
                } else if (t.name == "p" && footnotes == 0) {
                    in_paragraph = !t.empty;
                    paragraph.clear();
                    level = level_of(attr(t.attrs, "style").value_or(""));
                } else if (in_paragraph && (t.name == "br" || t.name == "lnbr" || t.name == "crbr")) {
                    paragraph += '\n';
                } else if (in_paragraph && t.name == "tab") {
                    paragraph += '\t';
                }
                body += t.empty ? 0 : 1;
            }
        } else if (t.type == Token::Type::Close) {
            if (t.name == "section-prototypes" || t.name == "prototype") {
                prototypes = std::max(0, prototypes - 1);
            }
            if (body == 0) {
                continue;
            }
            if (--body <= footnotes) {
                footnotes = 0;
            }
            if (t.name == "p" && in_paragraph) {
                in_paragraph = false;
                std::string s = cleaned(paragraph, false);
                s.erase(s.find_last_not_of(" \t\n") + 1);
                if (s.empty()) {
                    continue;
                }
                const std::string tag = level < 0 ? "p" : "h" + std::to_string(std::max(1, level));
                out.html += "<" + tag + ">";
                escape_html(out.html, s);
                out.html += "</" + tag + ">";
                out.text += s;
                out.text += '\n';
            }
        }
    }
    return blank(out.text) ? std::nullopt : std::optional(out.done());
}

const Bytes* part(const Parts& parts, const std::string& name) {
    const auto it = parts.find(name);
    return it == parts.end() || it->second.empty() ? nullptr : &it->second;
}

}  // namespace

bool is_pages(std::string_view extension) {
    return extension == "pages";
}

bool is_numbers(std::string_view extension) {
    return extension == "numbers";
}

bool wanted(std::string_view name) {
    if (name == "index.xml" || name == "QuickLook/Preview.pdf" || name == "QuickLook/Thumbnail.jpg" || name == "preview.jpg" ||
        name == ".iwph" || name == ".iwpv2") {
        return true;
    }
    if (!name.starts_with("Index/") || !name.ends_with(".iwa")) {
        return false;
    }
    // the window's state and the package's own list of parts aren't shown (tables can be in CalculationEngine.iwa)
    return !name.starts_with("Index/ViewState") && !name.starts_with("Index/Metadata");
}

std::optional<Bytes> unpack(Span iwa, std::size_t limit) {
    Bytes out;
    std::size_t at = 0;
    while (at < iwa.size()) {
        if (iwa.size() - at < 4 || iwa[at] != 0) {
            return std::nullopt;
        }
        const auto length = static_cast<std::size_t>(little(iwa, at + 1, 3));
        at += 4;
        if (length > iwa.size() - at) {
            return std::nullopt;
        }
        const Span block = iwa.subspan(at, length);
        at += length;
        std::size_t i = 0;
        std::uint64_t size = 0;
        const std::size_t start = out.size();
        if (!varint(block, i, size) || size > limit - start) {
            return std::nullopt;
        }
        const std::size_t end = start + static_cast<std::size_t>(size);
        while (i < block.size()) {
            const std::uint8_t tag = block[i++];
            std::size_t n = 0, back = 0;
            if ((tag & 3) == 0) {
                n = tag >> 2;
                if (n >= 60) {
                    const std::size_t more = n - 59;
                    if (more > block.size() - i) {
                        return std::nullopt;
                    }
                    n = static_cast<std::size_t>(little(block, i, more));
                    i += more;
                }
                ++n;
                if (n > block.size() - i || n > end - out.size()) {
                    return std::nullopt;
                }
                out.insert(out.end(), block.begin() + static_cast<std::ptrdiff_t>(i), block.begin() + static_cast<std::ptrdiff_t>(i + n));
                i += n;
                continue;
            }
            const std::size_t bytes = (tag & 3) == 1 ? 1 : (tag & 3) == 2 ? 2 : 4;
            if (bytes > block.size() - i) {
                return std::nullopt;
            }
            back = static_cast<std::size_t>(little(block, i, bytes));
            i += bytes;
            if (bytes == 1) {
                n = ((tag >> 2) & 7) + 4u;
                back |= static_cast<std::size_t>(tag >> 5) << 8;
            } else {
                n = (tag >> 2) + 1u;
            }
            if (back == 0 || back > out.size() - start || n > end - out.size()) {
                return std::nullopt;
            }
            for (std::size_t k = 0; k < n; ++k) {
                out.push_back(out[out.size() - back]);  // may overlap what it writes
            }
        }
        if (out.size() != end) {
            return std::nullopt;
        }
    }
    return out;
}

Result read(const Parts& parts, bool numbers) {
    Result out;
    if (parts.contains(".iwph") || parts.contains(".iwpv2")) {
        out.why_not = "It is protected with a password.";
        return out;
    }
    const auto as_text = [](const Bytes& b) { return std::string_view(reinterpret_cast<const char*>(b.data()), b.size()); };
    if (std::any_of(parts.begin(), parts.end(), [](const auto& p) { return p.first.ends_with(".iwa"); })) {
        const Archive a(parts);
        out.document = numbers ? modern_numbers(a) : modern_pages(a);
    } else if (const Bytes* pdf = part(parts, "QuickLook/Preview.pdf"); pdf != nullptr && !numbers) {
        out.pdf = *pdf;  // as it was laid out, pictures and all
    } else if (const Bytes* xml = part(parts, "index.xml")) {
        out.document = numbers ? old_numbers(as_text(*xml)) : old_pages(as_text(*xml));
    }
    if (out.document || !out.pdf.empty()) {
        return out;
    }
    if (const Bytes* pdf = part(parts, "QuickLook/Preview.pdf")) {
        out.pdf = *pdf;
        return out;
    }
    for (const char* name : {"preview.jpg", "QuickLook/Thumbnail.jpg"}) {
        if (const Bytes* picture = part(parts, name)) {
            out.picture = *picture;
            return out;
        }
    }
    out.why_not = parts.empty() ? "It is damaged, protected with a password, or not an iWork document."
                                : "There is nothing in it that can be shown.";
    return out;
}

}  // namespace fileem::iwork
