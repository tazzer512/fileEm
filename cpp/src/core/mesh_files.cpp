#include "core/mesh_files.h"

#include <array>
#include <bit>
#include <charconv>
#include <cmath>
#include <limits>
#include <stdexcept>
#include <vector>

#include "core/chars.h"

namespace fileem::mesh_files {

namespace {

using model3mf::Mesh;
using model3mf::Model;
using Point = std::array<float, 3>;

constexpr std::size_t kHeader = 84;  // binary STL: 80 bytes of anything and the count
constexpr std::size_t kFacet = 50;

std::uint32_t u32(const std::uint8_t* p) {
    return std::uint32_t{p[0]} | std::uint32_t{p[1]} << 8 | std::uint32_t{p[2]} << 16 | std::uint32_t{p[3]} << 24;
}

bool finite(const Point& p) {
    return std::isfinite(p[0]) && std::isfinite(p[1]) && std::isfinite(p[2]);
}

[[noreturn]] void too_big() {
    throw std::runtime_error("it has too many triangles");
}

/// STL repeats every corner: the same points become one vertex (a table of indexes, linear probing).
class Welder {
public:
    explicit Welder(Mesh& mesh) : mesh_(mesh), table_(1u << 12, kEmpty) {}

    std::uint32_t add(Point p) {
        for (float& v : p) {
            v = v == 0 ? 0.0F : v;  // -0 is 0
        }
        if ((count() + 1) * 2 > table_.size()) {
            grow();
        }
        std::size_t at = slot(p);
        while (table_[at] != kEmpty) {
            const float* v = &mesh_.vertices[std::size_t{table_[at]} * 3];
            if (v[0] == p[0] && v[1] == p[1] && v[2] == p[2]) {
                return table_[at];
            }
            at = (at + 1) & (table_.size() - 1);
        }
        if (count() >= model3mf::MAX_VERTICES) {
            too_big();
        }
        table_[at] = static_cast<std::uint32_t>(count());
        mesh_.vertices.insert(mesh_.vertices.end(), p.begin(), p.end());
        return table_[at];
    }

    void triangle(const std::array<Point, 3>& t) {
        if (!finite(t[0]) || !finite(t[1]) || !finite(t[2])) {
            return;
        }
        if (mesh_.triangles.size() / 3 >= model3mf::MAX_TRIANGLES) {
            too_big();
        }
        for (const Point& p : t) {
            mesh_.triangles.push_back(add(p));
        }
    }

private:
    static constexpr std::uint32_t kEmpty = std::numeric_limits<std::uint32_t>::max();

    std::size_t count() const { return mesh_.vertices.size() / 3; }
    std::size_t slot(const Point& p) const {
        std::uint64_t h = 0x9E3779B97F4A7C15ull;
        for (const float v : p) {
            h = (h ^ std::bit_cast<std::uint32_t>(v)) * 0xFF51AFD7ED558CCDull;
            h ^= h >> 32;
        }
        return static_cast<std::size_t>(h) & (table_.size() - 1);
    }
    void grow() {
        table_.assign(table_.size() * 4, kEmpty);
        for (std::size_t i = 0; i < count(); ++i) {
            std::size_t at = slot({mesh_.vertices[i * 3], mesh_.vertices[i * 3 + 1], mesh_.vertices[i * 3 + 2]});
            while (table_[at] != kEmpty) {
                at = (at + 1) & (table_.size() - 1);
            }
            table_[at] = static_cast<std::uint32_t>(i);
        }
    }

    Mesh& mesh_;
    std::vector<std::uint32_t> table_;
};

bool blank(char c) {
    return c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '\f' || c == '\v';
}

/// The next word of `s` from `at`, which moves past it; empty at the end.
std::string_view word(std::string_view s, std::size_t& at) {
    while (at < s.size() && blank(s[at])) {
        ++at;
    }
    const std::size_t from = at;
    while (at < s.size() && !blank(s[at])) {
        ++at;
    }
    return s.substr(from, at - from);
}

float number(std::string_view w) {
    if (!w.empty() && w[0] == '+') {
        w.remove_prefix(1);
    }
    double v = 0;
    const auto r = chars::from_chars(w.data(), w.data() + w.size(), v);
    if (w.empty() || r.ec != std::errc() || r.ptr != w.data() + w.size()) {
        return std::numeric_limits<float>::quiet_NaN();
    }
    return static_cast<float>(v);
}

std::optional<Model> finished(Mesh&& mesh) {
    if (mesh.triangles.empty()) {
        return std::nullopt;
    }
    Model m;
    m.unit.clear();  // neither format says what a unit is
    m.meshes.push_back(std::move(mesh));
    m.instances.push_back({});
    return m;
}

bool is(std::string_view w, std::string_view lower) {
    if (w.size() != lower.size()) {
        return false;
    }
    for (std::size_t i = 0; i < w.size(); ++i) {
        const char c = w[i] >= 'A' && w[i] <= 'Z' ? static_cast<char>(w[i] - 'A' + 'a') : w[i];
        if (c != lower[i]) {
            return false;
        }
    }
    return true;
}

std::optional<Model> text_stl(std::string_view s, const std::stop_token& stop) {
    Mesh mesh;
    Welder weld(mesh);
    std::array<Point, 3> corners{};
    std::size_t have = 0, n = 0;
    for (std::size_t at = 0; at < s.size();) {
        if (++n % 65536 == 0 && stop.stop_requested()) {
            return std::nullopt;
        }
        const std::string_view w = word(s, at);
        if (is(w, "vertex")) {
            Point p{};
            for (float& v : p) {
                v = number(word(s, at));
            }
            corners[have++] = p;
            if (have == 3) {
                weld.triangle(corners);
                have = 0;
            }
        } else if (is(w, "outer") || is(w, "facet")) {
            have = 0;
        }
    }
    return finished(std::move(mesh));
}

}  // namespace

bool is_stl(std::string_view extension) {
    return extension == "stl";
}

bool is_obj(std::string_view extension) {
    return extension == "obj";
}

std::optional<Model> read_stl(std::span<const std::uint8_t> file, std::stop_token stop) {
    const std::string_view text(reinterpret_cast<const char*>(file.data()), file.size());
    // the size tells: programs write "solid" at the start of binary files too
    const std::uint64_t count = file.size() >= kHeader ? u32(file.data() + 80) : 0;
    const bool exact = file.size() >= kHeader && kHeader + count * kFacet == file.size();
    std::size_t at = 0;
    if (!exact && is(word(text.substr(0, 4096), at), "solid")) {
        if (auto m = text_stl(text, stop); m || stop.stop_requested()) {
            return m;
        }
    }
    if (file.size() < kHeader) {
        return std::nullopt;
    }
    if (kHeader + count * kFacet > file.size()) {
        throw std::runtime_error("the file is cut short or is not an STL file");
    }
    if (count > model3mf::MAX_TRIANGLES) {
        too_big();
    }
    Mesh mesh;
    mesh.triangles.reserve(static_cast<std::size_t>(count) * 3);
    Welder weld(mesh);
    for (std::size_t i = 0; i < count; ++i) {
        if (i % 65536 == 0 && stop.stop_requested()) {
            return std::nullopt;
        }
        const std::uint8_t* p = file.data() + kHeader + i * kFacet + 12;  // after the normal
        std::array<Point, 3> corners{};
        for (Point& c : corners) {
            for (float& v : c) {
                v = std::bit_cast<float>(u32(p));
                p += 4;
            }
        }
        weld.triangle(corners);
    }
    return finished(std::move(mesh));
}

std::optional<Model> read_obj(std::string_view s, std::stop_token stop) {
    Mesh mesh;
    std::vector<std::uint32_t> face;
    std::size_t n = 0;
    constexpr std::uint32_t kBad = std::numeric_limits<std::uint32_t>::max();
    for (std::size_t at = 0; at < s.size();) {
        if (++n % 65536 == 0 && stop.stop_requested()) {
            return std::nullopt;
        }
        // a line, going on after one that ends with a backslash
        const std::size_t from = at;
        std::size_t end = from;
        for (;;) {
            end = std::min(s.find('\n', end), s.size());
            const std::size_t last = end > from && s[end - 1] == '\r' ? end - 1 : end;
            if (end >= s.size() || last == from || s[last - 1] != '\\') {
                break;
            }
            ++end;
        }
        const std::string_view line = s.substr(from, end - from);
        at = end + 1;
        std::size_t k = 0;
        const std::string_view what = word(line, k);
        if (what == "v") {
            if (mesh.vertices.size() / 3 >= model3mf::MAX_VERTICES) {
                too_big();
            }
            const float x = number(word(line, k)), y = number(word(line, k)), z = number(word(line, k));
            mesh.vertices.insert(mesh.vertices.end(), {x, -z, y});  // Y up to Z up
        } else if (what == "f") {
            face.clear();
            const auto have = static_cast<std::int64_t>(mesh.vertices.size() / 3);
            for (std::string_view w = word(line, k); !w.empty(); w = word(line, k)) {
                if (w == "\\") {
                    continue;
                }
                std::int64_t index = 0;
                const auto r = std::from_chars(w.data(), w.data() + w.size(), index);
                const bool ok = r.ec == std::errc() && (r.ptr == w.data() + w.size() || *r.ptr == '/');
                index = index < 0 ? have + index : index - 1;
                face.push_back(ok && index >= 0 && index < static_cast<std::int64_t>(model3mf::MAX_VERTICES)
                                   ? static_cast<std::uint32_t>(index)
                                   : kBad);
            }
            for (std::size_t c = 2; c < face.size(); ++c) {
                if (face[0] == kBad || face[c - 1] == kBad || face[c] == kBad) {
                    continue;
                }
                if (mesh.triangles.size() / 3 >= model3mf::MAX_TRIANGLES) {
                    too_big();
                }
                mesh.triangles.insert(mesh.triangles.end(), {face[0], face[c - 1], face[c]});
            }
        }
    }
    // only now is every vertex known: triangles whose corners don't exist (or aren't numbers) go
    const std::size_t vertices = mesh.vertices.size() / 3;
    std::size_t kept = 0;
    for (std::size_t t = 0; t + 2 < mesh.triangles.size(); t += 3) {
        bool ok = true;
        for (std::size_t c = 0; c < 3 && ok; ++c) {
            const std::size_t v = mesh.triangles[t + c];
            ok = v < vertices && finite({mesh.vertices[v * 3], mesh.vertices[v * 3 + 1], mesh.vertices[v * 3 + 2]});
        }
        if (ok) {
            for (std::size_t c = 0; c < 3; ++c) {
                mesh.triangles[kept++] = mesh.triangles[t + c];
            }
        }
    }
    mesh.triangles.resize(kept);
    // vertices no triangle can use would still count for the model's size
    for (float& v : mesh.vertices) {
        v = std::isfinite(v) ? v : 0.0F;
    }
    return finished(std::move(mesh));
}

}  // namespace fileem::mesh_files
