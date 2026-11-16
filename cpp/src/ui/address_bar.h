#pragma once
// The address bar (port of AddressBar): breadcrumbs for the folder, a click on the empty part or
// Ctrl+L turns it into a text field that takes a typed path.

#include <QLineEdit>
#include <QStackedLayout>
#include <QToolButton>
#include <QWidget>
#include <filesystem>
#include <functional>
#include <optional>
#include <vector>

namespace fileem::ui {

class CrumbRow;

class AddressBar : public QWidget {
    Q_OBJECT

public:
    explicit AddressBar(QWidget* parent = nullptr);

    void set_path(const std::filesystem::path& p);
    const std::filesystem::path& path() const { return path_; }
    bool is_editing() const;
    /// Shows the text field with the current path selected.
    void edit();
    /// Ends editing without navigating.
    void stop_editing();
    /// Types `text` as the user would and presses Enter (the field's own commit).
    void commit_text(const QString& text);

    /// The breadcrumb buttons (their texts as the user reads them), left to right.
    std::vector<QToolButton*> crumb_buttons() const;
    QLineEdit* field() const { return field_; }
    /// The breadcrumbs hide their leading entries when the path doesn't fit.
    int hidden_crumbs() const;

signals:
    void navigate(const std::filesystem::path& target);
    /// Editing ended (or a path was handed over): the file list gets the focus back.
    void done();

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    void commit();

    QStackedLayout* stack_ = nullptr;
    CrumbRow* crumbs_ = nullptr;
    QLineEdit* field_ = nullptr;
    std::filesystem::path path_;
};

}  // namespace fileem::ui
