// 3MF models: reading the meshes and the build, drawing them, and reading entries out of the ZIP.
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <cmath>
#include <fstream>
#include <map>

#include "core/model3mf.h"
#include "fixtures.h"
#include "ops/zip_entries.h"
#include "temp_dir.h"

using namespace fileem;
using fileem::testing::TempDir;

namespace {

/// Reads parts out of a list of them, as a ZIP would.
model3mf::ReadPart parts_of(const std::vector<std::pair<std::string, fixtures::Bytes>>& parts) {
    std::map<std::string, fixtures::Bytes> by_name(parts.begin(), parts.end());
    return [by_name](const std::string& name) -> std::optional<std::vector<std::uint8_t>> {
        const auto it = by_name.find(name);
        if (it == by_name.end()) {
            return std::nullopt;
        }
        return it->second;
    };
}

model3mf::ReadPart only_model(const std::string& xml) {
    return parts_of({{"3D/3dmodel.model", fixtures::text(xml)}});
}

const std::string kHead = "<model unit=\"millimeter\" xmlns=\"http://schemas.microsoft.com/3dmanufacturing/core/2015/02\">";

}  // namespace

TEST_CASE("a 3MF model: its objects placed by the build, its size, triangles and metadata", "[3mf]") {
    fixtures::ThreeMfSpec spec;
    spec.boxes = {{10, 20, 30, 0, 0, 0}, {5, 5, 5, 100, 0, 0}};
    spec.title = "Bracket &amp; clip";
    const auto m = model3mf::read(parts_of(fixtures::threemf_parts(spec)));
    REQUIRE(m);
    CHECK(m->instances.size() == 2);
    CHECK(m->triangles() == 24);
    const auto size = m->size_mm();
    REQUIRE(size);
    CHECK((*size)[0] == Catch::Approx(105));  // the second box sits at x 100 and is 5 wide
    CHECK((*size)[1] == Catch::Approx(20));
    CHECK((*size)[2] == Catch::Approx(30));
    CHECK(m->metadata.at("Title") == "Bracket & clip");
}

TEST_CASE("3MF objects in another part (Bambu Studio, PrusaSlicer) are found through their components", "[3mf]") {
    fixtures::ThreeMfSpec spec;
    spec.boxes = {{10, 10, 10, 0, 0, 0}, {10, 10, 10, 0, 50, 0}};
    spec.component_part = "3D/Objects/object_1.model";
    const auto m = model3mf::read(parts_of(fixtures::threemf_parts(spec)));
    REQUIRE(m);
    CHECK(m->instances.size() == 2);
    CHECK((*m->size_mm())[1] == Catch::Approx(60));
}

TEST_CASE("3MF units are turned into millimetres, transforms rotate and scale", "[3mf]") {
    fixtures::ThreeMfSpec spec;
    spec.unit = "inch";
    spec.boxes = {{1, 2, 3, 0, 0, 0}};
    auto m = model3mf::read(parts_of(fixtures::threemf_parts(spec)));
    REQUIRE(m);
    CHECK((*m->size_mm())[0] == Catch::Approx(25.4));
    CHECK((*m->size_mm())[2] == Catch::Approx(76.2));

    // a quarter turn about z and twice the size: x and y swap and double
    const std::string xml = kHead + "<resources><object id=\"1\"><mesh><vertices><vertex x=\"0\" y=\"0\" z=\"0\"/>"
                            "<vertex x=\"4\" y=\"0\" z=\"0\"/><vertex x=\"0\" y=\"1\" z=\"0\"/></vertices><triangles>"
                            "<triangle v1=\"0\" v2=\"1\" v3=\"2\"/></triangles></mesh></object></resources>"
                            "<build><item objectid=\"1\" transform=\"0 2 0 -2 0 0 0 0 2 0 0 0\"/></build></model>";
    m = model3mf::read(only_model(xml));
    REQUIRE(m);
    CHECK((*m->size_mm())[0] == Catch::Approx(2));
    CHECK((*m->size_mm())[1] == Catch::Approx(8));
}

TEST_CASE("without a build, every object of the model is drawn; without _rels the usual part name is used", "[3mf]") {
    const std::string xml = kHead + "<resources><object id=\"7\"><mesh><vertices><vertex x=\"0\" y=\"0\" z=\"0\"/>"
                            "<vertex x=\"1\" y=\"0\" z=\"0\"/><vertex x=\"0\" y=\"1\" z=\"0\"/></vertices><triangles>"
                            "<triangle v1=\"0\" v2=\"1\" v3=\"2\"/></triangles></mesh></object></resources></model>";
    const auto m = model3mf::read(only_model(xml));
    REQUIRE(m);
    CHECK(m->triangles() == 1);
    CHECK(model3mf::start_part("<Relationships><Relationship Type=\"http://schemas.microsoft.com/3dmanufacturing/2013/01/"
                               "3dmodel\" Target=\"/3D/Other.model\" Id=\"r\"/></Relationships>") == "3D/Other.model");
}

TEST_CASE("damaged and hostile 3MF models are refused, never followed", "[3mf]") {
    CHECK_FALSE(model3mf::read(parts_of({})));  // no model part
    CHECK_FALSE(model3mf::read(only_model(kHead + "<resources/></model>")));  // no triangles
    // a triangle naming a vertex that isn't there
    CHECK_THROWS(model3mf::read(only_model(kHead + "<resources><object id=\"1\"><mesh><vertices><vertex x=\"0\" y=\"0\" "
                                                   "z=\"0\"/></vertices><triangles><triangle v1=\"0\" v2=\"1\" v3=\"9\"/>"
                                                   "</triangles></mesh></object></resources></model>")));
    // an object made of itself: nesting stops
    CHECK_THROWS(model3mf::read(only_model(kHead + "<resources><object id=\"1\"><components><component objectid=\"1\"/>"
                                                   "</components></object></resources><build><item objectid=\"1\"/>"
                                                   "</build></model>")));
    // a vertex with a coordinate that isn't a number
    CHECK_THROWS(model3mf::read(only_model(kHead + "<resources><object id=\"1\"><mesh><vertices><vertex x=\"a\" y=\"0\" "
                                                   "z=\"0\"/></vertices></mesh></object></resources></model>")));
    // components pointing at parts that aren't there, objects that aren't there: nothing to draw
    CHECK_FALSE(model3mf::read(only_model(kHead + "<resources><object id=\"1\"><components><component p:path=\"/3D/no.model\" "
                                                  "objectid=\"5\"/></components></object></resources><build><item "
                                                  "objectid=\"1\"/><item objectid=\"77\"/></build></model>")));
    // cut short anywhere: no crash
    const auto parts = fixtures::threemf_parts({});
    const std::string whole(parts[2].second.begin(), parts[2].second.end());
    for (std::size_t n = 0; n < whole.size(); n += 7) {
        try {
            (void)model3mf::read(only_model(whole.substr(0, n)));
        } catch (const std::runtime_error&) {
        }
    }
    // a stop request ends the reading
    std::stop_source stop;
    stop.request_stop();
    CHECK_THROWS(model3mf::read(parts_of(fixtures::threemf_parts({})), stop.get_token()));
}

TEST_CASE("a model is drawn shaded on a clear background, its visible faces in different light", "[3mf]") {
    fixtures::ThreeMfSpec spec;
    spec.boxes = {{20, 20, 20, 0, 0, 0}};
    const auto m = model3mf::read(parts_of(fixtures::threemf_parts(spec)));
    REQUIRE(m);
    const auto pic = model3mf::render(*m, 200);
    REQUIRE(pic.width > 0);
    REQUIRE(pic.height > 0);
    CHECK(std::max(pic.width, pic.height) <= 200);
    const auto px = [&](int x, int y) { return &pic.rgba[(static_cast<std::size_t>(y) * pic.width + x) * 4]; };
    CHECK(px(0, 0)[3] == 0);  // a corner is clear
    CHECK(px(pic.width / 2, pic.height / 2)[3] == 255);  // the middle is the box
    // from the front, the right and above three faces show: top, front and right, each lit differently
    const int top = px(pic.width / 2, pic.height / 5)[0];
    const int left = px(pic.width / 4, pic.height * 3 / 5)[0];
    const int right = px(pic.width * 3 / 4, pic.height * 3 / 5)[0];
    CHECK(top != left);
    CHECK(left != right);
    // a stop request gives nothing
    std::stop_source stop;
    stop.request_stop();
    CHECK(model3mf::render(*m, 200, stop.get_token()).width == 0);
}

TEST_CASE("ZIP entries are read by name without case, and never past the limit", "[3mf][zip]") {
    TempDir dir;
    const auto zip = dir.path() / "a.zip";
    {
        const auto bytes = fixtures::zip_store({{"Dir/One.txt", fixtures::text("first")}, {"two.bin", fixtures::Bytes(5000, 3)}});
        std::ofstream(zip, std::ios::binary).write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    }
    const auto names = ops::zip_entries::names(zip);
    REQUIRE(names);
    CHECK(*names == std::vector<std::string>{"Dir/One.txt", "two.bin"});
    CHECK(ops::zip_entries::read(zip, "/dir/one.TXT", 100) == fixtures::text("first"));
    CHECK(ops::zip_entries::read(zip, "two.bin", 10000) == fixtures::Bytes(5000, 3));
    CHECK_FALSE(ops::zip_entries::read(zip, "two.bin", 4999));  // bigger than asked
    CHECK_FALSE(ops::zip_entries::read(zip, "missing", 100));

    // all that are asked for, in one walk
    const auto all = [](const std::string&) { return true; };
    const auto both = ops::zip_entries::read_all(zip, all, 5000, 10000);
    REQUIRE(both);
    CHECK(both->size() == names->size());
    CHECK(both->at("two.bin") == fixtures::Bytes(5000, 3));
    const auto one = ops::zip_entries::read_all(zip, [](const std::string& n) { return n == "two.bin"; }, 5000, 10000);
    REQUIRE(one);
    CHECK(one->size() == 1);
    CHECK_FALSE(ops::zip_entries::read_all(zip, all, 4999, 10000)->contains("two.bin"));  // bigger than one may be
    CHECK_FALSE(ops::zip_entries::read_all(zip, all, 5000, 4999)->contains("two.bin"));   // than all may be together
    const auto not_zip = dir.path() / "b.zip";
    std::ofstream(not_zip) << "not a zip";
    CHECK_FALSE(ops::zip_entries::names(not_zip));
    CHECK_FALSE(ops::zip_entries::read(not_zip, "x", 100));
    CHECK_FALSE(ops::zip_entries::read_all(not_zip, all, 100, 100));
}

// ---- the 3D view's geometry (bake) ----

TEST_CASE("a baked 3MF scene holds every placed copy, centred, in chunks that keep only their own vertices",
          "[3mf][3d]") {
    fixtures::ThreeMfSpec spec;
    spec.boxes = {{10, 20, 30, 0, 0, 0}, {10, 10, 10, 40, 0, 0}};  // 12 triangles each, x from 0 to 50
    const auto m = model3mf::read(parts_of(fixtures::threemf_parts(spec)));
    REQUIRE(m);
    const model3mf::Scene whole = model3mf::bake(*m);
    CHECK(whole.triangles == 24);
    REQUIRE(whole.chunks.size() == 1);
    CHECK(whole.chunks[0].indices.size() == 72);
    CHECK(whole.chunks[0].positions.size() == 16 * 3);  // 8 corners per box, each placed once
    CHECK(whole.center[0] == Catch::Approx(25));
    CHECK(whole.center[1] == Catch::Approx(10));
    CHECK(whole.center[2] == Catch::Approx(15));
    CHECK(whole.radius == Catch::Approx(std::sqrt(50.0 * 50 + 20 * 20 + 30 * 30) / 2));
    // centred: the box spans -25 .. 25 in x
    float lo = 1e9f, hi = -1e9f;
    for (std::size_t k = 0; k < whole.chunks[0].positions.size(); k += 3) {
        lo = std::min(lo, whole.chunks[0].positions[k]);
        hi = std::max(hi, whole.chunks[0].positions[k]);
    }
    CHECK(lo == Catch::Approx(-25));
    CHECK(hi == Catch::Approx(25));

    // five triangles per chunk: 24 triangles in 5 chunks, every index within its own chunk's vertices
    const model3mf::Scene split = model3mf::bake(*m, 5);
    CHECK(split.triangles == 24);
    CHECK(split.chunks.size() == 5);
    for (const auto& c : split.chunks) {
        CHECK(c.indices.size() <= 15);
        for (const std::uint32_t i : c.indices) {
            CHECK(i < c.positions.size() / 3);
        }
    }
}

TEST_CASE("baking refuses more placed triangles than the 3D view takes, and stops when asked", "[3mf][3d]") {
    model3mf::Model m;
    m.meshes.push_back({{0, 0, 0, 1, 0, 0, 0, 1, 0}, {0, 1, 2}});
    // one triangle placed past the limit: refused before anything is copied
    m.instances.resize(model3mf::MAX_SHOWN_TRIANGLES + 1);
    CHECK_THROWS_AS(model3mf::bake(m), std::runtime_error);

    m.instances.resize(200'000);
    std::stop_source stop;
    stop.request_stop();
    CHECK(model3mf::bake(m, model3mf::CHUNK_TRIANGLES, stop.get_token()).chunks.empty());
}
