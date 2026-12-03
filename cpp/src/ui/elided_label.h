#pragma once
// A one-line label for paths in windows that must keep their width (the progress window): a text that doesn't fit
// loses its start ("…/folder/file.txt"), so the file name stays in sight, and the whole text is its tooltip. It
// never asks for more width than it has: a long path can't make its window grow.

#include <QLabel>
#include <QString>

namespace fileem::ui {

class ElidedLabel : public QLabel {
    Q_OBJECT

public:
    explicit ElidedLabel(QWidget* parent = nullptr);

    /// The whole text; what shows is cut from the left to the label's width.
    void set_full_text(const QString& text);
    const QString& full_text() const { return full_; }

    QSize sizeHint() const override;
    QSize minimumSizeHint() const override;

protected:
    void resizeEvent(QResizeEvent* event) override;

private:
    void elide();
    QString full_;
};

}  // namespace fileem::ui
