#include "core/model3mf.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>
#include <string_view>

#include "core/chars.h"
#include "core/text.h"

namespace fileem::model3mf {

namespace {

// ---- a small XML scanner: start tags with their attributes, end tags, the text in between ----

struct Tag {
    std::string_view name;  // without its namespace prefix ("vertex" for "m:vertex")
    std::vector<std::pair<std::string_view, std::string_view>> attributes;  // names without prefix, raw values
    std::string_view raw_attributes;
    bool end = false;         // </name>
    bool self_closing = false;  // <name ... />
};

std::string_view local(std::string_view name) {
    const auto colon = name.find(':');
    return colon == std::string_view::npos ? name : name.substr(colon + 1);
}

bool is_space(char c) {
    return c == ' ' || c == '\t' || c == '\n' || c == '\r';
}

class Scanner {
public:
    explicit Scanner(std::string_view xml) : xml_(xml) {}

    /// The next tag; `text` gets the text before it. False at the end.
    bool next(Tag& tag, std::string_view* text = nullptr) {
        for (;;) {
            const auto open = xml_.find('<', pos_);
            if (open == std::string_view::npos) {
                return false;
            }
            if (text != nullptr) {
                *text = xml_.substr(pos_, open - pos_);
            }
            if (xml_.compare(open, 4, "<!--") == 0) {
                const auto close = xml_.find("-->", open + 4);
                pos_ = close == std::string_view::npos ? xml_.size() : close + 3;
                continue;
            }
            if (xml_.compare(open, 9, "<![CDATA[") == 0) {
                const auto close = xml_.find("]]>", open + 9);
                pos_ = close == std::string_view::npos ? xml_.size() : close + 3;
                continue;
            }
            const auto close = xml_.find('>', open + 1);
            if (close == std::string_view::npos) {
                return false;
            }
            pos_ = close + 1;
            std::string_view inner = xml_.substr(open + 1, close - open - 1);
            if (inner.empty() || inner.front() == '?' || inner.front() == '!') {
                continue;  // <?xml ...?>, <!DOCTYPE ...>
            }
            tag = Tag{};
            if (inner.front() == '/') {
                tag.end = true;
                inner.remove_prefix(1);
            }
            if (!inner.empty() && inner.back() == '/') {
                tag.self_closing = true;
                inner.remove_suffix(1);
            }
            std::size_t n = 0;
            while (n < inner.size() && !is_space(inner[n])) {
                ++n;
            }
            tag.name = local(inner.substr(0, n));
            tag.raw_attributes = inner.substr(n);
            return true;
        }
    }

private:
    std::string_view xml_;
    std::size_t pos_ = 0;
};

/// The attribute `name` (without prefix) of a tag's attribute text.
std::optional<std::string_view> attribute(std::string_view attrs, std::string_view name) {
    std::size_t i = 0;
    while (i < attrs.size()) {
        while (i < attrs.size() && is_space(attrs[i])) {
            ++i;
        }
        const auto eq = attrs.find('=', i);
        if (eq == std::string_view::npos) {
            return std::nullopt;
        }
        std::string_view key = attrs.substr(i, eq - i);
        while (!key.empty() && is_space(key.back())) {
            key.remove_suffix(1);
        }
        std::size_t q = eq + 1;
        while (q < attrs.size() && is_space(attrs[q])) {
            ++q;
        }
        if (q >= attrs.size() || (attrs[q] != '"' && attrs[q] != '\'')) {
            return std::nullopt;
        }
        const auto end = attrs.find(attrs[q], q + 1);
        if (end == std::string_view::npos) {
            return std::nullopt;
        }
        if (local(key) == name) {
            return attrs.substr(q + 1, end - q - 1);
        }
        i = end + 1;
    }
    return std::nullopt;
}

std::string unescape(std::string_view s) {
    std::string out;
    for (std::size_t i = 0; i < s.size(); ++i) {
        if (s[i] != '&') {
            out += s[i];
            continue;
        }
        const auto semi = s.find(';', i);
        if (semi == std::string_view::npos || semi - i > 10) {
            out += s[i];
            continue;
        }
        const std::string_view e = s.substr(i + 1, semi - i - 1);
        char32_t cp = 0;
        if (e == "amp") cp = '&';
        else if (e == "lt") cp = '<';
        else if (e == "gt") cp = '>';
        else if (e == "quot") cp = '"';
        else if (e == "apos") cp = '\'';
        else if (e.size() > 1 && e[0] == '#') {
            unsigned long v = 0;
            const bool hex = e[1] == 'x';
            for (const char c : e.substr(hex ? 2 : 1)) {
                const int d = c >= '0' && c <= '9' ? c - '0' : hex && c >= 'a' && c <= 'f' ? c - 'a' + 10 : hex && c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
                if (d < 0 || v > 0x10FFFF) {
                    v = 0;
                    break;
                }
                v = v * (hex ? 16 : 10) + static_cast<unsigned long>(d);
            }
            if (v > 0 && v <= 0x10FFFF && (v < 0xD800 || v >= 0xE000)) {
                cp = static_cast<char32_t>(v);
            }
        }
        if (cp == 0) {
            out += s[i];
            continue;
        }
        text::append(out, cp);
        i = semi;
    }
    return out;
}

std::optional<double> number(std::string_view attrs, std::string_view name) {
    const auto v = attribute(attrs, name);
    if (!v) {
        return std::nullopt;
    }
    std::string_view s = *v;
    while (!s.empty() && is_space(s.front())) {
        s.remove_prefix(1);
    }
    if (!s.empty() && s.front() == '+') {
        s.remove_prefix(1);
    }
    double d = 0;
    const auto r = chars::from_chars(s.data(), s.data() + s.size(), d);
    if (r.ec != std::errc() || !std::isfinite(d)) {
        return std::nullopt;
    }
    return d;
}

std::optional<std::uint32_t> index(std::string_view attrs, std::string_view name) {
    const auto v = attribute(attrs, name);
    if (!v || v->empty()) {
        return std::nullopt;
    }
    std::uint64_t n = 0;
    for (const char c : *v) {
        if (c < '0' || c > '9' || n > 0xFFFFFFFFull) {
            return std::nullopt;
        }
        n = n * 10 + static_cast<std::uint64_t>(c - '0');
    }
    return n > 0xFFFFFFFFull ? std::nullopt : std::optional<std::uint32_t>(static_cast<std::uint32_t>(n));
}

std::optional<Transform> transform(std::string_view attrs) {
    const auto v = attribute(attrs, "transform");
    if (!v) {
        return IDENTITY;
    }
    Transform t{};
    std::string_view s = *v;
    for (double& m : t) {
        while (!s.empty() && is_space(s.front())) {
            s.remove_prefix(1);
        }
        const auto r = chars::from_chars(s.data(), s.data() + s.size(), m);
        if (r.ec != std::errc() || !std::isfinite(m)) {
            return std::nullopt;
        }
        s.remove_prefix(static_cast<std::size_t>(r.ptr - s.data()));
    }
    return t;
}

Transform compose(const Transform& a, const Transform& b) {
    // p * a, then * b
    Transform r{};
    for (int row = 0; row < 4; ++row) {
        for (int col = 0; col < 3; ++col) {
            double sum = row == 3 ? b[9 + static_cast<std::size_t>(col)] : 0;
            for (int k = 0; k < 3; ++k) {
                sum += a[static_cast<std::size_t>(row * 3 + k)] * b[static_cast<std::size_t>(k * 3 + col)];
            }
            r[static_cast<std::size_t>(row * 3 + col)] = sum;
        }
    }
    return r;
}

std::array<double, 3> apply(const Transform& t, double x, double y, double z) {
    return {x * t[0] + y * t[3] + z * t[6] + t[9], x * t[1] + y * t[4] + z * t[7] + t[10],
            x * t[2] + y * t[5] + z * t[8] + t[11]};
}

std::string part_name(std::string_view path) {
    std::string p(path);
    while (!p.empty() && p.front() == '/') {
        p.erase(0, 1);
    }
    return p;
}

struct Component {
    std::string part;  // where the object is ("" = the same part)
    std::uint32_t id = 0;
    Transform transform = IDENTITY;
};

struct Object {
    std::optional<std::size_t> mesh;  // into Model::meshes
    std::vector<Component> components;
};

struct Loader {
    const ReadPart& read_part;
    std::stop_token stop;
    Model model;
    std::map<std::string, std::map<std::uint32_t, Object>> parts;  // part -> id -> object
    std::size_t vertices = 0;
    std::size_t triangles = 0;

    void check_stop() const {
        if (stop.stop_requested()) {
            throw std::runtime_error("stopped");
        }
    }

    /// Reads a part's objects (once). The start part's build items go into `build`.
    void load(const std::string& name, std::vector<Component>* build) {
        if (parts.count(name) != 0) {
            return;
        }
        if (parts.size() >= MAX_PARTS) {
            throw std::runtime_error("too many model parts");
        }
        auto& objects = parts[name];
        const auto bytes = read_part(name);
        if (!bytes) {
            return;
        }
        const std::string_view xml(reinterpret_cast<const char*>(bytes->data()), bytes->size());
        Scanner scan(xml);
        Tag tag;
        std::string_view text;
        Object* object = nullptr;
        Mesh* mesh = nullptr;
        std::optional<std::string> metadata_name;
        std::size_t steps = 0;
        while (scan.next(tag, &text)) {
            if ((++steps & 0xFFFF) == 0) {
                check_stop();
            }
            if (metadata_name && build != nullptr) {
                model.metadata[*metadata_name] = unescape(text);
                metadata_name.reset();
            }
            if (tag.end) {
                if (tag.name == "object") {
                    object = nullptr;
                    mesh = nullptr;
                } else if (tag.name == "mesh") {
                    mesh = nullptr;
                }
                continue;
            }
            const std::string_view attrs = tag.raw_attributes;
            if (tag.name == "vertex" && mesh != nullptr) {
                const auto x = number(attrs, "x");
                const auto y = number(attrs, "y");
                const auto z = number(attrs, "z");
                if (!x || !y || !z) {
                    throw std::runtime_error("a vertex without its coordinates");
                }
                if (++vertices > MAX_VERTICES) {
                    throw std::runtime_error("too many vertices");
                }
                mesh->vertices.insert(mesh->vertices.end(),
                                      {static_cast<float>(*x), static_cast<float>(*y), static_cast<float>(*z)});
            } else if (tag.name == "triangle" && mesh != nullptr) {
                const auto a = index(attrs, "v1");
                const auto b = index(attrs, "v2");
                const auto c = index(attrs, "v3");
                const std::size_t count = mesh->vertices.size() / 3;
                if (!a || !b || !c || *a >= count || *b >= count || *c >= count) {
                    throw std::runtime_error("a triangle with a vertex that isn't there");
                }
                if (++triangles > MAX_TRIANGLES) {
                    throw std::runtime_error("too many triangles");
                }
                mesh->triangles.insert(mesh->triangles.end(), {*a, *b, *c});
            } else if (tag.name == "object") {
                const auto id = index(attrs, "id");
                object = id ? &objects[*id] : nullptr;
                mesh = nullptr;
                if (tag.self_closing) {
                    object = nullptr;
                }
            } else if (tag.name == "mesh" && object != nullptr && !object->mesh) {
                object->mesh = model.meshes.size();
                model.meshes.emplace_back();
                mesh = &model.meshes.back();
            } else if (tag.name == "component" && object != nullptr) {
                const auto id = index(attrs, "objectid");
                const auto t = transform(attrs);
                if (id && t) {
                    const auto path = attribute(attrs, "path");
                    object->components.push_back({path ? part_name(*path) : name, *id, *t});
                }
            } else if (tag.name == "item" && build != nullptr) {
                const auto id = index(attrs, "objectid");
                const auto t = transform(attrs);
                if (id && t) {
                    const auto path = attribute(attrs, "path");
                    build->push_back({path ? part_name(*path) : name, *id, *t});
                }
            } else if (tag.name == "model" && build != nullptr) {
                if (const auto unit = attribute(attrs, "unit")) {
                    model.unit = std::string(*unit);
                }
            } else if (tag.name == "metadata" && build != nullptr && !tag.self_closing) {
                if (const auto n = attribute(attrs, "name")) {
                    metadata_name = unescape(*n);
                }
            }
        }
    }

    void place(const Component& c, const Transform& parent, int depth) {
        if (depth > 16) {
            throw std::runtime_error("components nested too deep");
        }
        load(c.part, nullptr);
        const auto part = parts.find(c.part);
        if (part == parts.end()) {
            return;
        }
        const auto object = part->second.find(c.id);
        if (object == part->second.end()) {
            return;
        }
        const Transform t = compose(c.transform, parent);
        if (object->second.mesh) {
            if (model.instances.size() >= MAX_INSTANCES) {
                throw std::runtime_error("too many placed objects");
            }
            model.instances.push_back({*object->second.mesh, t});
        }
        // copy: loading another part may add objects and move this map's nodes? (std::map nodes are stable)
        const std::vector<Component> components = object->second.components;
        for (const Component& child : components) {
            place(child, t, depth + 1);
        }
    }
};

double unit_mm(const std::string& unit) {
    if (unit == "micron") return 0.001;
    if (unit == "centimeter") return 10;
    if (unit == "inch") return 25.4;
    if (unit == "foot") return 304.8;
    if (unit == "meter") return 1000;
    return 1;  // millimeter, the default
}

}  // namespace

std::size_t Model::triangles() const {
    std::size_t n = 0;
    for (const Instance& i : instances) {
        n += meshes[i.mesh].triangles.size() / 3;
    }
    return n;
}

std::optional<std::array<double, 3>> Model::size_mm() const {
    std::array<double, 3> lo{}, hi{};
    bool any = false;
    for (const Instance& i : instances) {
        const auto& v = meshes[i.mesh].vertices;
        for (std::size_t k = 0; k + 2 < v.size(); k += 3) {
            const auto p = apply(i.transform, v[k], v[k + 1], v[k + 2]);
            for (std::size_t d = 0; d < 3; ++d) {
                lo[d] = any ? std::min(lo[d], p[d]) : p[d];
                hi[d] = any ? std::max(hi[d], p[d]) : p[d];
            }
            any = true;
        }
    }
    if (!any) {
        return std::nullopt;
    }
    const double mm = unit_mm(unit);
    return std::array<double, 3>{(hi[0] - lo[0]) * mm, (hi[1] - lo[1]) * mm, (hi[2] - lo[2]) * mm};
}

std::string start_part(std::string_view rels) {
    Scanner scan(rels);
    Tag tag;
    while (scan.next(tag)) {
        if (tag.end || tag.name != "Relationship") {
            continue;
        }
        const auto type = attribute(tag.raw_attributes, "Type");
        const auto target = attribute(tag.raw_attributes, "Target");
        if (type && target && type->ends_with("/3dmodel")) {
            return part_name(*target);
        }
    }
    return {};
}

std::optional<Model> read(const ReadPart& read_part, std::stop_token stop) {
    std::string start;
    if (const auto rels = read_part("_rels/.rels")) {
        start = start_part(std::string_view(reinterpret_cast<const char*>(rels->data()), rels->size()));
    }
    if (start.empty()) {
        start = "3D/3dmodel.model";
    }
    Loader loader{read_part, stop, {}, {}, 0, 0};
    std::vector<Component> build;
    loader.load(start, &build);
    if (build.empty()) {
        // no build: everything the start part has, where it is
        for (const auto& [id, object] : loader.parts[start]) {
            build.push_back({start, id, IDENTITY});
        }
    }
    for (const Component& item : build) {
        loader.check_stop();
        loader.place(item, IDENTITY, 0);
    }
    if (loader.model.triangles() == 0) {
        return std::nullopt;
    }
    return std::move(loader.model);
}

Picture render(const Model& model, int side, std::stop_token stop) {
    constexpr int SS = 2;  // supersampling: each pixel is the mean of SS x SS samples
    // the view: from the front (-y), the right (+x) and above (+z); orthographic
    const std::array<double, 3> eye = [] {
        const double x = 0.62, y = -1.0, z = 0.78;
        const double n = std::sqrt(x * x + y * y + z * z);
        return std::array<double, 3>{x / n, y / n, z / n};
    }();
    const std::array<double, 3> right = [&] {
        const double x = -eye[1], y = eye[0];  // up (0,0,1) x eye, flattened
        const double n = std::sqrt(x * x + y * y);
        return std::array<double, 3>{x / n, y / n, 0};
    }();
    const std::array<double, 3> up = {eye[1] * right[2] - eye[2] * right[1], eye[2] * right[0] - eye[0] * right[2],
                                      eye[0] * right[1] - eye[1] * right[0]};
    // the light: from above, a little left of the eye
    const std::array<double, 3> light = [&] {
        const double x = eye[0] - 0.35, y = eye[1] - 0.1, z = eye[2] + 0.6;
        const double n = std::sqrt(x * x + y * y + z * z);
        return std::array<double, 3>{x / n, y / n, z / n};
    }();

    // screen positions of every placed vertex
    struct P {
        float x, y, depth;
    };
    std::vector<std::vector<P>> screen(model.instances.size());
    double lo_x = std::numeric_limits<double>::max(), hi_x = -lo_x, lo_y = lo_x, hi_y = -lo_x;
    for (std::size_t i = 0; i < model.instances.size(); ++i) {
        const Instance& in = model.instances[i];
        const auto& v = model.meshes[in.mesh].vertices;
        screen[i].reserve(v.size() / 3);
        for (std::size_t k = 0; k + 2 < v.size(); k += 3) {
            const auto p = apply(in.transform, v[k], v[k + 1], v[k + 2]);
            const double sx = p[0] * right[0] + p[1] * right[1] + p[2] * right[2];
            const double sy = p[0] * up[0] + p[1] * up[1] + p[2] * up[2];
            const double d = p[0] * eye[0] + p[1] * eye[1] + p[2] * eye[2];  // bigger: nearer
            screen[i].push_back({static_cast<float>(sx), static_cast<float>(sy), static_cast<float>(d)});
            lo_x = std::min(lo_x, sx);
            hi_x = std::max(hi_x, sx);
            lo_y = std::min(lo_y, sy);
            hi_y = std::max(hi_y, sy);
        }
    }
    Picture pic;
    if (lo_x > hi_x || side <= 0) {
        return pic;
    }
    const double w = std::max(hi_x - lo_x, 1e-9), h = std::max(hi_y - lo_y, 1e-9);
    const int margin = std::max(2, side / 40);
    const double scale = (side - 2 * margin) / std::max(w, h);
    pic.width = std::max(1, static_cast<int>(std::ceil(w * scale)) + 2 * margin);
    pic.height = std::max(1, static_cast<int>(std::ceil(h * scale)) + 2 * margin);
    const int W = pic.width * SS, H = pic.height * SS;
    const double s = scale * SS;
    std::vector<float> zbuf(static_cast<std::size_t>(W) * H, -std::numeric_limits<float>::infinity());
    std::vector<std::uint8_t> shade(static_cast<std::size_t>(W) * H, 0);

    for (std::size_t i = 0; i < model.instances.size(); ++i) {
        const Instance& in = model.instances[i];
        const auto& tri = model.meshes[in.mesh].triangles;
        const auto& v = model.meshes[in.mesh].vertices;
        const auto& sp = screen[i];
        for (std::size_t t = 0; t + 2 < tri.size(); t += 3) {
            if (stop.stop_requested()) {  // every triangle: a hostile one may cover the whole picture
                return {};
            }
            const std::uint32_t ia = tri[t], ib = tri[t + 1], ic = tri[t + 2];
            // the face's normal in world space, for the light (both sides lit: windings differ between files)
            const auto a = apply(in.transform, v[ia * 3], v[ia * 3 + 1], v[ia * 3 + 2]);
            const auto b = apply(in.transform, v[ib * 3], v[ib * 3 + 1], v[ib * 3 + 2]);
            const auto c = apply(in.transform, v[ic * 3], v[ic * 3 + 1], v[ic * 3 + 2]);
            const double ux = b[0] - a[0], uy = b[1] - a[1], uz = b[2] - a[2];
            const double vx = c[0] - a[0], vy = c[1] - a[1], vz = c[2] - a[2];
            double nx = uy * vz - uz * vy, ny = uz * vx - ux * vz, nz = ux * vy - uy * vx;
            const double nl = std::sqrt(nx * nx + ny * ny + nz * nz);
            if (!(nl > 0)) {
                continue;  // degenerate
            }
            nx /= nl;
            ny /= nl;
            nz /= nl;
            if (nx * eye[0] + ny * eye[1] + nz * eye[2] < 0) {
                nx = -nx;  // the side facing the eye
                ny = -ny;
                nz = -nz;
            }
            const double lit = std::max(0.0, nx * light[0] + ny * light[1] + nz * light[2]);
            const auto level = static_cast<std::uint8_t>(std::clamp(1.0 + 254.0 * (0.42 + 0.58 * lit), 1.0, 255.0));

            const auto to_px = [&](const P& p) {
                return std::array<double, 3>{(p.x - lo_x) * s + margin * SS, (hi_y - p.y) * s + margin * SS, p.depth};
            };
            const auto A = to_px(sp[ia]), B = to_px(sp[ib]), C = to_px(sp[ic]);
            const double area = (B[0] - A[0]) * (C[1] - A[1]) - (B[1] - A[1]) * (C[0] - A[0]);
            if (std::abs(area) < 1e-12) {
                continue;
            }
            const int x0 = std::max(0, static_cast<int>(std::floor(std::min({A[0], B[0], C[0]}))));
            const int x1 = std::min(W - 1, static_cast<int>(std::ceil(std::max({A[0], B[0], C[0]}))));
            const int y0 = std::max(0, static_cast<int>(std::floor(std::min({A[1], B[1], C[1]}))));
            const int y1 = std::min(H - 1, static_cast<int>(std::ceil(std::max({A[1], B[1], C[1]}))));
            for (int y = y0; y <= y1; ++y) {
                const double py = y + 0.5;
                for (int x = x0; x <= x1; ++x) {
                    const double px = x + 0.5;
                    const double w0 = ((B[0] - px) * (C[1] - py) - (B[1] - py) * (C[0] - px)) / area;
                    const double w1 = ((C[0] - px) * (A[1] - py) - (C[1] - py) * (A[0] - px)) / area;
                    const double w2 = 1 - w0 - w1;
                    if (w0 < 0 || w1 < 0 || w2 < 0) {
                        continue;
                    }
                    const auto depth = static_cast<float>(w0 * A[2] + w1 * B[2] + w2 * C[2]);
                    const std::size_t at = static_cast<std::size_t>(y) * W + x;
                    if (depth > zbuf[at]) {
                        zbuf[at] = depth;
                        shade[at] = level;
                    }
                }
            }
        }
    }
    // down to the picture: a neutral blue-grey, the light's level times the colour, coverage as alpha
    pic.rgba.assign(static_cast<std::size_t>(pic.width) * pic.height * 4, 0);
    constexpr double base[3] = {150, 172, 205};
    for (int y = 0; y < pic.height; ++y) {
        for (int x = 0; x < pic.width; ++x) {
            double sum = 0;
            int covered = 0;
            for (int dy = 0; dy < SS; ++dy) {
                for (int dx = 0; dx < SS; ++dx) {
                    const std::uint8_t l = shade[static_cast<std::size_t>(y * SS + dy) * W + (x * SS + dx)];
                    if (l != 0) {
                        sum += l;
                        ++covered;
                    }
                }
            }
            if (covered == 0) {
                continue;
            }
            const double level = sum / covered / 255.0;
            std::uint8_t* px = &pic.rgba[(static_cast<std::size_t>(y) * pic.width + x) * 4];
            for (int k = 0; k < 3; ++k) {
                px[k] = static_cast<std::uint8_t>(std::clamp(base[k] * level * 1.15, 0.0, 255.0));
            }
            px[3] = static_cast<std::uint8_t>(255 * covered / (SS * SS));
        }
    }
    return pic;
}

Scene bake(const Model& model, std::size_t chunk_triangles, std::stop_token stop) {
    if (model.triangles() > MAX_SHOWN_TRIANGLES) {
        throw std::runtime_error("too many triangles to show");
    }
    chunk_triangles = std::max<std::size_t>(1, chunk_triangles);
    Scene scene;
    // the bounding box of what is placed
    std::array<double, 3> lo{}, hi{};
    bool any = false;
    for (const Instance& in : model.instances) {
        const auto& v = model.meshes[in.mesh].vertices;
        for (std::size_t k = 0; k + 2 < v.size(); k += 3) {
            const auto p = apply(in.transform, v[k], v[k + 1], v[k + 2]);
            for (std::size_t d = 0; d < 3; ++d) {
                lo[d] = any ? std::min(lo[d], p[d]) : p[d];
                hi[d] = any ? std::max(hi[d], p[d]) : p[d];
            }
            any = true;
        }
    }
    if (!any) {
        return scene;
    }
    double diagonal = 0;
    for (std::size_t d = 0; d < 3; ++d) {
        scene.center[d] = (lo[d] + hi[d]) / 2;
        diagonal += (hi[d] - lo[d]) * (hi[d] - lo[d]);
    }
    scene.radius = std::sqrt(diagonal) / 2;

    // each copy's triangles, its vertices placed and numbered per chunk (a vertex goes into a chunk once)
    constexpr std::uint32_t NONE = std::numeric_limits<std::uint32_t>::max();
    std::vector<std::uint32_t> slot;      // mesh vertex -> its index in the current chunk, or NONE
    std::vector<std::uint32_t> touched;   // the slots set for the current chunk and copy, to clear them again
    Chunk chunk;
    const auto clear_slots = [&] {
        for (const std::uint32_t v : touched) {
            slot[v] = NONE;
        }
        touched.clear();
    };
    const auto finish_chunk = [&] {
        if (!chunk.indices.empty()) {
            scene.triangles += chunk.indices.size() / 3;
            scene.chunks.push_back(std::move(chunk));
        }
        chunk = Chunk{};
        clear_slots();
    };
    std::size_t done = 0;
    for (const Instance& in : model.instances) {
        const Mesh& mesh = model.meshes[in.mesh];
        const std::size_t vertices = mesh.vertices.size() / 3;
        if (slot.size() < vertices) {
            slot.resize(vertices, NONE);
        }
        for (std::size_t t = 0; t + 2 < mesh.triangles.size(); t += 3) {
            if ((++done & 0xFFFF) == 0 && stop.stop_requested()) {
                return {};
            }
            if (chunk.indices.size() / 3 >= chunk_triangles) {
                finish_chunk();
            }
            for (std::size_t k = 0; k < 3; ++k) {
                const std::uint32_t v = mesh.triangles[t + k];
                if (slot[v] == NONE) {
                    slot[v] = static_cast<std::uint32_t>(chunk.positions.size() / 3);
                    touched.push_back(v);
                    const auto p = apply(in.transform, mesh.vertices[v * 3], mesh.vertices[v * 3 + 1],
                                         mesh.vertices[v * 3 + 2]);
                    chunk.positions.insert(chunk.positions.end(), {static_cast<float>(p[0] - scene.center[0]),
                                                                    static_cast<float>(p[1] - scene.center[1]),
                                                                    static_cast<float>(p[2] - scene.center[2])});
                }
                chunk.indices.push_back(slot[v]);
            }
        }
        clear_slots();  // the next copy places the vertices differently
    }
    finish_chunk();
    return scene;
}

}  // namespace fileem::model3mf
