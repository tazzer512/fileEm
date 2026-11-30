#pragma once
// The Properties window (port of ui/PropertiesDialog): non-modal; type, location, link target,
// size, dates and attributes of one item, or the total of several. Nothing is read on the UI
// thread: the facts come from the listed entries, the rest (the entries when the caller has none,
// the link target, the owner, the folder walk `measure::totals`) from one job that stops when the
// window closes.

#include <QDialog>
#include <QLabel>
#include <filesystem>
#include <functional>
#include <stop_token>
#include <string>
#include <vector>

#include "core/file_entry.h"
#include "core/jobs.h"
#include "core/measure.h"
#include "ui/services.h"

class QFormLayout;

namespace fileem::ui {

class PropertiesWindow : public QDialog {
    Q_OBJECT

public:
    /// `entries`: the listed entries of `paths` (same order), when the caller has them; otherwise the
    /// job reads them and the window says "Reading…" until then.
    PropertiesWindow(Services& services, QWidget* owner, std::vector<std::filesystem::path> paths,
                     std::vector<FileEntry> entries = {});
    ~PropertiesWindow() override;

    /// The folder walk (`measure::totals` by default); tests install one that waits for the stop
    /// request, to see that closing the window stops a walk in progress. nullptr restores the default.
    using Measure = std::function<Totals(const std::vector<std::filesystem::path>&, std::stop_token,
                                         const std::function<void(const Totals&)>&)>;
    static void set_measure_for_tests(Measure measure);

    const std::vector<std::filesystem::path>& paths() const { return paths_; }
    /// The text of a value by name: "name", "type", "location", "link-target", "size", "contains",
    /// "created", "modified", "accessed", "attributes", "hidden", "selected"; empty when not shown.
    QString value(const QString& field) const;
    /// The job that reads the details and counts folders (a copy shares the job).
    JobHandle measure_job() const { return job_; }
    /// Whether the counting has finished.
    bool counted() const { return counted_; }

private:
    /// What the job found out.
    struct Details {
        std::vector<FileEntry> entries;
        std::string link_target;
        std::string attributes;
    };
    void build(const std::vector<FileEntry>& entries);
    void show_details(const Details& details);
    void show_totals(const Totals& t);
    void add_row(const QString& field, const QString& label, const QString& text);

    Services& services_;
    std::vector<std::filesystem::path> paths_;
    QFormLayout* form_ = nullptr;
    QLabel* size_ = nullptr;
    QLabel* contains_ = nullptr;
    QLabel* reading_ = nullptr;
    QWidget* attributes_separator_ = nullptr;
    bool built_ = false;
    JobHandle job_;
    bool counted_ = false;
};

}  // namespace fileem::ui
