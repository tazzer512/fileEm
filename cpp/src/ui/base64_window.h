#pragma once
// The Base64 tool (C++ only, asked for 2026-12-08), opened from the toolbar's Tools menu: text in, Encode or Decode,
// the result below (decoded bytes that aren't UTF-8 text show as hex), a URL-safe choice, Copy, and "Use as input" to
// go on with the result. Like the other secondary windows it is parentless and kept above the main window.

#include <QCheckBox>
#include <QLabel>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QWidget>

namespace fileem::ui {

class Base64Window : public QWidget {
    Q_OBJECT

public:
    explicit Base64Window(QWidget* owner);

    void encode();
    void decode();
    /// Puts the result in the input, for another round.
    void use_result();

    // ---- test hooks ----
    QPlainTextEdit* input() const { return input_; }
    QPlainTextEdit* output() const { return output_; }
    QCheckBox* url_safe() const { return url_safe_; }
    /// What the status line says: "12 bytes", or why the input doesn't decode.
    QString status() const { return status_->text(); }
    QPushButton* button(const QString& object_name) const;

private:
    void show_result(const QString& text, const QString& status, bool error);

    QPlainTextEdit* input_ = nullptr;
    QPlainTextEdit* output_ = nullptr;
    QCheckBox* url_safe_ = nullptr;
    QLabel* status_ = nullptr;
};

}  // namespace fileem::ui
