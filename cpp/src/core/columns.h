#pragma once
// The Details view's columns and their session state (port of FileTable's column handling): ids,
// titles, default widths and visibility, the column order, and the sort. The keys are the Java
// app's: columns.order, columns.<id>.width / .visible, sort.column, sort.ascending.

#include <array>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "core/listing.h"
#include "core/session.h"

namespace fileem::columns {

enum class Column { Name, Size, Type, Modified, Created, Accessed, Extension, Attributes };
constexpr int kCount = 8;

constexpr Column kAll[kCount] = {Column::Name,    Column::Size,     Column::Type,      Column::Modified,
                                 Column::Created, Column::Accessed, Column::Extension, Column::Attributes};

constexpr int index(Column c) {
    return static_cast<int>(c);
}

struct Info {
    const char* id;
    const char* title;
    int default_width;
    bool default_visible;
    /// The sort this column stands for; none for the columns the Sort by menu doesn't offer.
    std::optional<listing::SortKey> sort;
};

const Info& info(Column c);
std::optional<Column> from_id(std::string_view id);

/// Widths, visibility and order of all columns, hidden ones included.
struct Layout {
    std::array<int, kCount> width{};
    std::array<bool, kCount> visible{};
    /// Every column once, in the order they are shown (hidden ones keep their place).
    std::vector<Column> order;

    /// The defaults.
    Layout();
    static Layout restore(const Session& session);
    void save(Session& session) const;
    /// The shown columns in order.
    std::vector<Column> shown() const;
};

/// The narrowest the Name column gets when the columns are fitted to the list's width, and the other columns.
constexpr int kFitMinName = 120;
constexpr int kFitMinOther = 50;

/// The widths the shown columns get in a list `available` px wide (C++ only; Java's table scrolled sideways). `preferred`
/// are the shown columns' saved widths in order, `name_at` the position of the Name column among them (-1: not shown).
/// When they don't fit, Name gives up its width first, down to kFitMinName, then the others shrink in proportion to
/// what each has above kFitMinOther; a column already narrower than its minimum stays as it is. They never grow past
/// `preferred`, and when even the minimums don't fit the list scrolls sideways.
std::vector<int> fit(const std::vector<int>& preferred, int name_at, int available);

struct Sort {
    /// nullopt: not sorted by a column (folders first, then by name).
    std::optional<Column> column = Column::Name;
    bool ascending = true;

    static Sort restore(const Session& session);
    void save(Session& session) const;
    /// The key the list is ordered by: the column's, or the name.
    listing::SortKey key() const;
};

}  // namespace fileem::columns
