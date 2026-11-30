#include "ui/properties_window.h"

#include <QToolButton>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QFrame>
#include <QLineEdit>
#include <QPointer>
#include <QVBoxLayout>
#include <optional>
#include <system_error>

#include "core/file_entry.h"
#include "core/formats.h"
#include "core/fs_util.h"
#include "ui/keep_above.h"
#include "ui/qt_text.h"
#include "ui/mdi.h"

namespace fileem::ui {

namespace fs = std::filesystem;

namespace {

QLineEdit* read_only(const QString& text, QWidget* parent) {
    auto* f = new QLineEdit(text, parent);
    f->setReadOnly(true);
    f->setMinimumWidth(320);
    f->setCursorPosition(0);
    return f;
}

QFrame* separator(QWidget* parent) {
    auto* line = new QFrame(parent);
    line->setFrameShape(QFrame::HLine);
    line->setFrameShadow(QFrame::Sunken);
    return line;
}

}  // namespace

namespace {
PropertiesWindow::Measure g_measure;  // set by tests only, before a window opens (UI thread)
}  // namespace

void PropertiesWindow::set_measure_for_tests(Measure measure) {
    g_measure = std::move(measure);
}

PropertiesWindow::PropertiesWindow(Services& services, QWidget* owner, std::vector<fs::path> paths,
                                   std::vector<FileEntry> entries)
    : QDialog(nullptr), services_(services), paths_(std::move(paths)) {
    setObjectName(QStringLiteral("properties-window"));
    setModal(false);
    // Not in the main window's hierarchy: a window-modal dialog there (rename, errors) would block
    // it. The main window closes it with itself; it never decides when the application quits.
    setAttribute(Qt::WA_QuitOnClose, false);
    if (owner != nullptr) {
        setWindowIcon(owner->windowIcon());
    }
    new KeepAbove(owner, this);
    setAttribute(Qt::WA_DeleteOnClose);
    auto* outer = new QVBoxLayout(this);
    form_ = new QFormLayout;
    form_->setHorizontalSpacing(14);
    form_->setVerticalSpacing(8);
    outer->addLayout(form_);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Close, this);
    buttons->setObjectName(QStringLiteral("properties-close"));
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::close);
    outer->addWidget(buttons);

    size_ = new QLabel(QStringLiteral("Calculating…"), this);
    size_->setObjectName(QStringLiteral("props-size"));
    contains_ = new QLabel(this);
    contains_->setObjectName(QStringLiteral("props-contains"));
    if (paths_.size() == 1) {
        setWindowTitle(qstr(fs_util::display_name(paths_[0]) + " Properties"));
    } else {
        setWindowTitle(QStringLiteral("%1 items Properties").arg(paths_.size()));
    }

    // Nothing here touches the file system (a dead mount would freeze the window): the facts come from the
    // listed entries the caller passes, everything else (reading the entries when there are none, the link
    // target, the owner, counting folders) from the job.
    const bool have_entries = entries.size() == paths_.size();
    if (have_entries) {
        build(entries);
    } else {
        reading_ = new QLabel(QStringLiteral("Reading…"), this);
        reading_->setObjectName(QStringLiteral("props-reading"));
        form_->addRow(reading_);
    }

    const QPointer<PropertiesWindow> self(this);
    std::shared_ptr<Dispatcher> dispatcher = services_.jobs.dispatcher();  // closed when the jobs end
    Measure walk = g_measure ? g_measure : Measure(measure::totals);
    job_ = services_.jobs.io(
        [self, dispatcher, walk = std::move(walk), paths = paths_,
         entries = have_entries ? std::move(entries) : std::vector<FileEntry>{}](std::stop_token stop) mutable {
            if (entries.empty()) {
                for (const fs::path& p : paths) {
                    check_cancelled(stop);
                    entries.push_back(FileEntry::read(p));
                }
            }
            Details details;
            if (entries.size() == 1) {
                const FileEntry& e = entries[0];
                if (e.is_symlink()) {
                    std::error_code ec;
                    const fs::path target = fs::read_symlink(e.path(), ec);
                    details.link_target = ec ? std::string("(unreadable)") : fs_util::to_utf8(target);
                }
                details.attributes = e.attributes();  // the owner lookup
            }
            const bool needs_walk = entries.size() > 1 || entries[0].is_directory();
            details.entries = std::move(entries);
            check_cancelled(stop);
            dispatcher->post([self, details = std::move(details)] {
                if (self) {
                    self->show_details(details);
                }
            });
            if (!needs_walk) {
                return std::optional<Totals>();
            }
            return std::optional<Totals>(walk(paths, stop, [self, dispatcher](const Totals& t) {
                dispatcher->post([self, t] {
                    if (self) {
                        self->show_totals(t);
                    }
                });
            }));
        },
        [self](std::optional<Totals> t) {
            if (self && t) {
                self->show_totals(*t);
                self->counted_ = true;
            }
        });
}

void PropertiesWindow::build(const std::vector<FileEntry>& entries) {
    built_ = true;
    if (paths_.size() == 1) {
        const fs::path& p = paths_[0];
        const FileEntry& e = entries[0];
        // Java's header: the item's 32 px type icon, then its name
        auto* icon = new QToolButton(this);
        icon->setObjectName(QStringLiteral("props-icon"));
        icon->setAutoRaise(true);
        icon->setFocusPolicy(Qt::NoFocus);
        icon->setAttribute(Qt::WA_TransparentForMouseEvents);
        icon->setIconSize(QSize(32, 32));
        icon->setIcon(mdi::for_category(e.category(), e.is_directory() && e.is_symlink()));
        icon->setAccessibleName(QStringLiteral("Name:"));
        auto* name = read_only(qstr(fs_util::display_name(p)), this);
        name->setObjectName(QStringLiteral("props-name"));
        form_->addRow(icon, name);
        form_->addRow(separator(this));
        add_row(QStringLiteral("type"), QStringLiteral("Type:"), qstr(e.type()));
        add_row(QStringLiteral("location"), QStringLiteral("Location:"),
                p.has_parent_path() ? qstr(fs_util::to_utf8(p.parent_path())) : QString());
        if (e.is_symlink()) {
            add_row(QStringLiteral("link-target"), QStringLiteral("Link target:"), QStringLiteral("…"));
        }
        form_->addRow(QStringLiteral("Size:"), size_);
        if (e.is_directory()) {
            form_->addRow(QStringLiteral("Contains:"), contains_);
        } else {
            size_->setText(qstr(formats::size_with_exact(std::max<std::int64_t>(0, e.size()))));
            contains_->hide();  // a plain file has nothing inside
            counted_ = true;
        }
        form_->addRow(separator(this));
        add_row(QStringLiteral("created"), QStringLiteral("Created:"), qstr(formats::date_long(e.created())));
        add_row(QStringLiteral("modified"), QStringLiteral("Modified:"), qstr(formats::date_long(e.modified())));
        add_row(QStringLiteral("accessed"), QStringLiteral("Accessed:"), qstr(formats::date_long(e.accessed())));
        attributes_separator_ = separator(this);
        form_->addRow(attributes_separator_);
        add_row(QStringLiteral("attributes"), QStringLiteral("Attributes:"), QStringLiteral("…"));
        add_row(QStringLiteral("hidden"), QStringLiteral("Hidden:"),
                e.is_hidden() ? QStringLiteral("Yes") : QStringLiteral("No"));
    } else {
        std::size_t files = 0;
        for (const FileEntry& e : entries) {
            if (!e.is_directory()) {
                ++files;
            }
        }
        add_row(QStringLiteral("name"), QStringLiteral("Items:"),
                QStringLiteral("%1 items selected").arg(paths_.size()));
        form_->addRow(separator(this));
        const fs::path parent = paths_[0].parent_path();
        bool same_parent = !parent.empty();
        for (const fs::path& p : paths_) {
            same_parent = same_parent && p.parent_path() == parent;
        }
        if (same_parent) {
            add_row(QStringLiteral("location"), QStringLiteral("Location:"), qstr(fs_util::to_utf8(parent)));
        }
        add_row(QStringLiteral("selected"), QStringLiteral("Selected:"),
                QStringLiteral("%1 files, %2 folders").arg(files).arg(paths_.size() - files));
        form_->addRow(QStringLiteral("Size:"), size_);
        form_->addRow(QStringLiteral("Contains:"), contains_);
    }
}

void PropertiesWindow::show_details(const Details& details) {
    if (!built_) {
        if (reading_ != nullptr) {
            form_->removeRow(reading_);  // deletes the label
            reading_ = nullptr;
        }
        build(details.entries);
    }
    if (auto* target = findChild<QLineEdit*>(QStringLiteral("props-link-target"))) {
        target->setText(qstr(details.link_target));
        target->setCursorPosition(0);
    }
    if (auto* attributes = findChild<QLabel*>(QStringLiteral("props-attributes"))) {
        if (details.attributes.empty()) {
            form_->removeRow(attributes);  // unreadable: no attributes, and no separator before them
            form_->removeRow(attributes_separator_);
            attributes_separator_ = nullptr;
        } else {
            attributes->setText(qstr(details.attributes));
        }
    }
}

PropertiesWindow::~PropertiesWindow() {
    job_.cancel();  // closing the window stops the counting
}

void PropertiesWindow::add_row(const QString& field, const QString& label, const QString& text) {
    const QString name = QStringLiteral("props-") + field;
    if (field == QLatin1String("name") || field == QLatin1String("location") || field == QLatin1String("link-target")) {
        // names and paths: a read-only field, so long ones can be scrolled and copied
        auto* f = read_only(text, this);
        f->setObjectName(name);
        form_->addRow(label, f);
        return;
    }
    auto* l = new QLabel(text, this);
    l->setObjectName(name);
    l->setTextFormat(Qt::PlainText);
    l->setTextInteractionFlags(Qt::TextSelectableByMouse);
    form_->addRow(label, l);
}

void PropertiesWindow::show_totals(const Totals& t) {
    size_->setText(qstr(formats::size_with_exact(static_cast<std::int64_t>(t.bytes))));
    contains_->setText(qstr(formats::count(static_cast<std::int64_t>(t.files)) + " files, " +
                            formats::count(static_cast<std::int64_t>(t.folders)) + " folders"));
}

QString PropertiesWindow::value(const QString& field) const {
    const QString name = QStringLiteral("props-") + field;
    if (const auto* e = findChild<QLineEdit*>(name)) {
        return e->text();
    }
    if (const auto* l = findChild<QLabel*>(name)) {
        return l->text();
    }
    return {};
}

}  // namespace fileem::ui
