#pragma once
// The small icons of the tab's bar, drawn in code (the Java app uses an icon font; the themes and icons of M15
// may replace these): one per view mode, the sort directions and the size buttons. The button that shows one
// carries the Java icon literal it stands for ("mdi2v-view-grid-outline") as its "icon-id" property, so tests can
// tell them apart.

#include <QIcon>
#include <QString>

#include "core/view_mode.h"

namespace fileem::ui::icons {

/// The icon of a view mode, in `color`.
QIcon view(view::Mode mode, const QColor& color);
/// "mdi2s-sort-ascending" / "mdi2s-sort-descending".
QIcon sort(bool ascending, const QColor& color);
/// The magnifier of the size buttons: "mdi2m-magnify-plus-outline" / "mdi2m-magnify-minus-outline".
QIcon magnify(bool plus, const QColor& color);
/// The Java icon literal of the sort button's icon.
QString sort_name(bool ascending);
/// The Java icon literal of a size button's icon.
QString magnify_name(bool plus);

}  // namespace fileem::ui::icons
