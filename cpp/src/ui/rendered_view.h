#pragma once
// Rendered Markdown and documents in the preview: read-only, links are not followed (a click would navigate away from
// the file), and nothing the file names is ever opened. A picture's address in it could be any file of the user, a pipe
// or a dead mount, and Qt would open it on the UI thread; only pictures written into the text itself (data:) are drawn.

#include <QTextBrowser>

namespace fileem::ui {

class RenderedView : public QTextBrowser {
    Q_OBJECT

public:
    explicit RenderedView(QWidget* parent = nullptr);

    /// Never null: for a null answer QTextDocument opens the file itself.
    QVariant loadResource(int type, const QUrl& name) override;
};

}  // namespace fileem::ui
