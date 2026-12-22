// Asked for 2026-12-22: STL and OBJ models in the 3D preview (core/mesh_files).
#include "core/mesh_files.h"

#include <array>
#include <bit>
#include <catch2/catch_test_macros.hpp>
#include <stdexcept>
#include <string>
#include <vector>

using namespace fileem;

namespace {

using Bytes = std::vector<std::uint8_t>;
using Corner = std::array<float, 3>;

std::span<const std::uint8_t> bytes(const std::string& s) {
    return {reinterpret_cast<const std::uint8_t*>(s.data()), s.size()};
}

void put(Bytes& out, std::uint32_t v) {
    for (int i = 0; i < 4; ++i) {
        out.push_back(static_cast<std::uint8_t>(v >> (8 * i)));
    }
}

Bytes binary_stl(const std::vector<std::array<Corner, 3>>& triangles, const std::string& header = "made here") {
    Bytes out(header.begin(), header.end());
    out.resize(80);
    put(out, static_cast<std::uint32_t>(triangles.size()));
    for (const auto& t : triangles) {
        out.insert(out.end(), 12, 0);  // the normal
        for (const Corner& c : t) {
            for (const float v : c) {
                put(out, std::bit_cast<std::uint32_t>(v));
            }
        }
        out.insert(out.end(), 2, 0);
    }
    return out;
}

const std::vector<std::array<Corner, 3>> kSquare = {{{{0, 0, 0}, {2, 0, 0}, {2, 3, 0}}}, {{{0, 0, 0}, {2, 3, 0}, {0, 3, 1}}}};

}  // namespace

TEST_CASE("a binary STL file is read and its shared corners are joined", "[mesh]") {
    const auto m = mesh_files::read_stl(binary_stl(kSquare));
    REQUIRE(m);
    CHECK(m->triangles() == 2);
    REQUIRE(m->meshes.size() == 1);
    CHECK(m->meshes[0].vertices.size() / 3 == 4);  // six corners, four places
    CHECK(m->unit.empty());                        // STL doesn't say
    const auto size = m->size_mm();
    REQUIRE(size);
    CHECK(*size == std::array<double, 3>{2, 3, 1});
    // programs write "solid" at the start of binary files too
    const auto solid = mesh_files::read_stl(binary_stl(kSquare, "solid from a CAD program"));
    REQUIRE(solid);
    CHECK(solid->triangles() == 2);
}

TEST_CASE("a text STL file is read, whatever its case and spacing", "[mesh]") {
    const std::string text = "SOLID x\r\n facet normal 0 0 1\r\n  outer loop\r\n   vertex 0 0 0\r\n   VERTEX 1.5e0 0 0\r\n"
                             "   vertex 0 +2 0\r\n  endloop\r\n endfacet\r\n"
                             "facet normal 0 0 1 outer loop vertex 0 0 0 vertex nan 0 0 vertex 0 1 0 endloop endfacet\n"
                             "endsolid x\n";
    const auto m = mesh_files::read_stl(bytes(text));
    REQUIRE(m);
    CHECK(m->triangles() == 1);  // the one with a corner that is no number is left out
    CHECK(*m->size_mm() == std::array<double, 3>{1.5, 2, 0});
}

TEST_CASE("a damaged STL file is refused", "[mesh]") {
    Bytes cut = binary_stl(kSquare);
    cut.resize(cut.size() - 10);
    CHECK_THROWS_AS(mesh_files::read_stl(cut), std::runtime_error);
    Bytes lie = binary_stl(kSquare);  // a count of four thousand million allocates nothing
    std::fill(lie.begin() + 80, lie.begin() + 84, std::uint8_t{0xff});
    CHECK_THROWS_AS(mesh_files::read_stl(lie), std::runtime_error);
    CHECK_FALSE(mesh_files::read_stl({}));
    CHECK_FALSE(mesh_files::read_stl(bytes("solid nothing\nendsolid nothing\n")));
    CHECK_FALSE(mesh_files::read_stl(binary_stl({})));
}

TEST_CASE("an OBJ file is read: faces as fans, indexes from the end, texture and normal indexes ignored", "[mesh]") {
    const std::string text = "# a square and a triangle\nmtllib x.mtl\nv 0 0 0\nv 2 0 0\nv 2 3 0\nv 0 3 0\nvt 0 0\nvn 0 0 1\n"
                             "usemtl red\nf 1/1/1 2/1/1 3//1 \\\n 4\nv 0 0 5\nf -5 -4 -1\n";
    const auto m = mesh_files::read_obj(text);
    REQUIRE(m);
    CHECK(m->triangles() == 3);
    // OBJ's Y is up: it becomes the view's Z, and the depth stays right-handed
    CHECK(*m->size_mm() == std::array<double, 3>{2, 5, 3});
    CHECK(m->meshes[0].triangles == std::vector<std::uint32_t>{0, 1, 2, 0, 2, 3, 0, 1, 4});
    CHECK(m->meshes[0].vertices[7] == 0);
    CHECK(m->meshes[0].vertices[8] == 3);
    CHECK(m->meshes[0].vertices[13] == -5);
}

TEST_CASE("faces of an OBJ file that name no vertex are left out", "[mesh]") {
    const auto m = mesh_files::read_obj("v 0 0 0\nv 1 0 0\nv 0 1 0\nv x 1 1\nf 1 2 3\nf 1 2 9\nf 0 1 2\nf -9 1 2\nf 1 2 4\n"
                                        "f 1 2\nf a b c\nf 99999999999999999999 1 2\n");
    REQUIRE(m);
    CHECK(m->triangles() == 1);
    CHECK_FALSE(mesh_files::read_obj("v 0 0 0\nv 1 0 0\n"));
    CHECK_FALSE(mesh_files::read_obj("f 1 2 3\n"));
    CHECK_FALSE(mesh_files::read_obj(""));
    CHECK_FALSE(mesh_files::read_obj("\\"));
}

TEST_CASE("the 3D formats are known by their extension", "[mesh]") {
    CHECK(mesh_files::is_stl("stl"));
    CHECK(mesh_files::is_obj("obj"));
    CHECK_FALSE(mesh_files::is_stl("obj"));
    CHECK_FALSE(mesh_files::is_obj("o"));
}
