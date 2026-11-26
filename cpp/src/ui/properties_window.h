#pragma once
// The Properties window (port of ui/PropertiesDialog): non-modal; type, location, link target,
// size, dates and attributes of one item, or the total of several. Folders are counted in the
// background (`measure::totals`); the walk stops when the window closes.

#include <QDialog>
#include <QLabel>
#include <filesystem>
#include <functional>
#include <stop_token>
#include <vector>

#include "core/jobs.h"
#include "core/measure.h"
#include "ui/services.h"

class QFormLayout;

namespace fileem::ui {

class PropertiesWindow : public QDialog {
    Q_OBJECT

public:
    PropertiesWindow(Services& services, QWidget* owner, std::vector<std::filesystem::path> paths);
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
    /// The folder-counting job (a copy shares the job); invalid when nothing needs counting.
    JobHandle measure_job() const { return job_; }
    /// Whether the counting has finished.
    bool counted() const { return counted_; }

private:
    void show_totals(const Totals& t);
    void add_row(const QString& field, const QString& label, const QString& text);

    Services& services_;
    std::vector<std::filesystem::path> paths_;
    QFormLayout* form_ = nullptr;
    QLabel* size_ = nullptr;
    QLabel* contains_ = nullptr;
    JobHandle job_;
    bool counted_ = false;
};

}  // namespace fileem::ui
