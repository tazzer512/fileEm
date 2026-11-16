// Tests of the Details columns and their session state (Java FileTable.restoreColumns / saveSort).
#include "core/columns.h"

#include <catch2/catch_test_macros.hpp>

#include "temp_dir.h"

using namespace fileem;
using fileem::columns::Column;
using fileem::testing::TempDir;

namespace {

std::vector<std::string> ids(const std::vector<Column>& cs) {
    std::vector<std::string> out;
    for (Column c : cs) {
        out.push_back(columns::info(c).id);
    }
    return out;
}

}  // namespace

TEST_CASE("the defaults show name, size, type and date modified", "[columns]") {
    TempDir dir;
    const auto session = Session::load(dir / "s.properties");
    const auto layout = columns::Layout::restore(*session);
    CHECK(ids(layout.shown()) == std::vector<std::string>{"name", "size", "type", "modified"});
    CHECK(layout.width[0] == 300);
    CHECK(ids(layout.order).size() == 8);
}

TEST_CASE("the session keeps visibility, widths and the order", "[columns]") {
    TempDir dir;
    const auto session = Session::load(dir / "s.properties");
    columns::Layout layout;
    layout.visible[static_cast<std::size_t>(columns::index(Column::Extension))] = true;
    layout.width[static_cast<std::size_t>(columns::index(Column::Size))] = 150;
    std::swap(layout.order[1], layout.order[2]);  // type before size
    layout.save(*session);
    CHECK(session->get("columns.extension.visible") == "true");
    CHECK(session->get("columns.size.width") == "150");
    CHECK(session->get("columns.order") == "name,type,size,modified,created,accessed,extension,attributes");

    const auto back = columns::Layout::restore(*session);
    CHECK(ids(back.shown()) == std::vector<std::string>{"name", "type", "size", "modified", "extension"});
    CHECK(back.width[static_cast<std::size_t>(columns::index(Column::Size))] == 150);
}

TEST_CASE("an order with unknown or missing ids is repaired", "[columns]") {
    TempDir dir;
    const auto session = Session::load(dir / "s.properties");
    session->put("columns.order", "size,bogus,name,size");
    const auto layout = columns::Layout::restore(*session);
    CHECK(ids(layout.order) == std::vector<std::string>{"size", "name", "type", "modified", "created", "accessed",
                                                        "extension", "attributes"});
}

TEST_CASE("a list always keeps one column", "[columns]") {
    TempDir dir;
    const auto session = Session::load(dir / "s.properties");
    for (Column c : columns::kAll) {
        session->put("columns." + std::string(columns::info(c).id) + ".visible", "false");
    }
    CHECK(columns::Layout::restore(*session).shown().size() == 1);
}

TEST_CASE("the sort is remembered; unsortable or unknown columns mean no column sort", "[columns]") {
    TempDir dir;
    const auto session = Session::load(dir / "s.properties");
    columns::Sort sort;
    CHECK(sort.column == Column::Name);
    sort.column = Column::Size;
    sort.ascending = false;
    sort.save(*session);
    CHECK(session->get("sort.column") == "size");
    CHECK(session->get("sort.ascending") == "false");
    const auto back = columns::Sort::restore(*session);
    CHECK(back.column == Column::Size);
    CHECK_FALSE(back.ascending);
    CHECK(back.key() == listing::SortKey::Size);

    session->put("sort.column", "attributes");
    CHECK_FALSE(columns::Sort::restore(*session).column);
    CHECK(columns::Sort::restore(*session).key() == listing::SortKey::Name);
    session->put("sort.column", "");
    CHECK_FALSE(columns::Sort::restore(*session).column);
}
