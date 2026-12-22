#include "ui/dialogs.h"

#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QLabel>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QPointer>
#include <QPushButton>
#include <QVBoxLayout>

#include "core/fs_util.h"
#include "ui/mdi.h"
#include "ui/qt_text.h"
#include "ui/themes.h"

namespace fileem::ui::dialogs {

namespace {

QDialog* make(QWidget* owner, const std::string& title) {
    auto* d = new QDialog(owner);
    d->setObjectName(QStringLiteral("dialog"));
    d->setWindowTitle(qstr(title));
    d->setAttribute(Qt::WA_DeleteOnClose);
    d->setWindowModality(Qt::WindowModal);
    d->setWindowIcon(themes::app_icon());  // also without a main window
    // the focus goes back to where it was when the dialog closes (keys keep working afterwards)
    QPointer<QWidget> before = QApplication::focusWidget();
    QObject::connect(d, &QDialog::finished, d, [before, owner] {
        if (owner != nullptr) {
            owner->activateWindow();
        }
        if (before) {
            before->setFocus();
        }
    });
    return d;
}

QLabel* text_label(const std::string& text, QWidget* parent) {
    auto* l = new QLabel(qstr(text), parent);
    l->setTextFormat(Qt::PlainText);  // file names are never markup
    l->setWordWrap(true);
    l->setTextInteractionFlags(Qt::TextSelectableByMouse);
    return l;
}

QPushButton* add_button(QDialogButtonBox* box, const QString& text, const char* name,
                        QDialogButtonBox::ButtonRole role) {
    QPushButton* b = box->addButton(text, role);
    b->setObjectName(QString::fromLatin1(name));
    return b;
}

}  // namespace

namespace {

/// The name dialog of ask_name and ask_name_async: `accept(name, d, editor, error, ok)` runs on OK for a valid name.
using NameAccept = std::function<void(const std::string&, QDialog*, QLineEdit*, QLabel*, QPushButton*)>;

QDialog* name_dialog(QWidget* owner, const std::string& title, const std::string& prompt, const std::string& initial,
                     NameAccept accept) {
    QDialog* d = make(owner, title);
    auto* layout = new QVBoxLayout(d);
    layout->addWidget(text_label(prompt, d));
    auto* editor = new QLineEdit(qstr(initial), d);
    editor->setObjectName(QStringLiteral("dialog-editor"));
    editor->setMinimumWidth(360);
    layout->addWidget(editor);
    auto* error = new QLabel(d);
    error->setObjectName(QStringLiteral("dialog-error"));
    error->setTextFormat(Qt::PlainText);
    error->setWordWrap(true);
    error->setStyleSheet(QStringLiteral("color: #c0392b;"));
    error->hide();
    layout->addWidget(error);
    auto* box = new QDialogButtonBox(d);
    QPushButton* ok = add_button(box, QStringLiteral("OK"), "dialog-ok", QDialogButtonBox::AcceptRole);
    ok->setDefault(true);
    QPushButton* cancel = add_button(box, QStringLiteral("Cancel"), "dialog-cancel", QDialogButtonBox::RejectRole);
    layout->addWidget(box);
    QObject::connect(cancel, &QPushButton::clicked, d, &QDialog::reject);
    QObject::connect(ok, &QPushButton::clicked, d, [d, editor, error, ok, accept = std::move(accept)] {
        if (!ok->isEnabled()) {
            return;  // a check is under way
        }
        const std::string name = utf8(editor->text().trimmed());
        if (const std::optional<std::string> message = fs_util::validate_name(name)) {
            error->setText(qstr(*message));
            error->show();
            return;  // stays open
        }
        accept(name, d, editor, error, ok);
    });
    d->open();
    // only the base name is selected, so typing keeps the extension
    const QString initial_text = qstr(initial);
    const int dot = static_cast<int>(initial_text.lastIndexOf(QLatin1Char('.')));
    editor->setFocus();
    editor->setSelection(0, dot > 0 ? dot : static_cast<int>(initial_text.size()));
    return d;
}

}  // namespace

QDialog* ask_name(QWidget* owner, const std::string& title, const std::string& prompt, const std::string& initial,
                  NameValidator validator, std::function<void(const std::string&)> on_accept) {
    return name_dialog(owner, title, prompt, initial,
                       [validator = std::move(validator), on_accept = std::move(on_accept)](
                           const std::string& name, QDialog* d, QLineEdit*, QLabel* error, QPushButton*) {
                           if (const std::optional<std::string> message =
                                   validator ? validator(name) : std::nullopt) {
                               error->setText(qstr(*message));
                               error->show();
                               return;  // stays open
                           }
                           d->accept();
                           on_accept(name);
                       });
}

QDialog* ask_name_async(QWidget* owner, const std::string& title, const std::string& prompt,
                        const std::string& initial, std::function<void(const std::string&, NameDone)> on_accept) {
    return name_dialog(owner, title, prompt, initial,
                       [on_accept = std::move(on_accept)](const std::string& name, QDialog* d, QLineEdit* editor,
                                                          QLabel* error, QPushButton* ok) {
                           editor->setReadOnly(true);
                           ok->setEnabled(false);
                           QPointer<QDialog> dialog(d);
                           on_accept(name, [dialog, editor, error, ok](std::optional<std::string> message) {
                               if (!dialog || !dialog->isVisible()) {
                                   return;  // cancelled or closed meanwhile (deleted later)
                               }
                               editor->setReadOnly(false);
                               ok->setEnabled(true);
                               if (message) {
                                   error->setText(qstr(*message));
                                   error->show();
                                   return;  // stays open
                               }
                               dialog->accept();
                           });
                       });
}

QDialog* ask_text(QWidget* owner, const std::string& title, const std::string& prompt, const std::string& initial,
                  std::function<void(const std::string&)> on_accept) {
    QDialog* d = make(owner, title);
    auto* layout = new QVBoxLayout(d);
    layout->addWidget(text_label(prompt, d));
    auto* editor = new QLineEdit(qstr(initial), d);
    editor->setObjectName(QStringLiteral("dialog-editor"));
    editor->setMinimumWidth(360);
    layout->addWidget(editor);
    auto* box = new QDialogButtonBox(d);
    QPushButton* ok = add_button(box, QStringLiteral("OK"), "dialog-ok", QDialogButtonBox::AcceptRole);
    ok->setDefault(true);
    QPushButton* cancel = add_button(box, QStringLiteral("Cancel"), "dialog-cancel", QDialogButtonBox::RejectRole);
    layout->addWidget(box);
    QObject::connect(cancel, &QPushButton::clicked, d, &QDialog::reject);
    QObject::connect(ok, &QPushButton::clicked, d, [d, editor, on_accept = std::move(on_accept)] {
        const std::string text = utf8(editor->text().trimmed());
        d->accept();
        on_accept(text);
    });
    d->open();
    editor->setFocus();
    editor->selectAll();
    return d;
}

QDialog* ask_command(QWidget* owner, const std::string& message, const std::vector<std::string>& history,
                     bool in_terminal, std::function<void(const std::string&, bool)> on_accept) {
    QDialog* d = make(owner, "Run command");
    auto* layout = new QVBoxLayout(d);
    layout->addWidget(text_label(message, d));
    auto* combo = new QComboBox(d);
    combo->setObjectName(QStringLiteral("dialog-command"));
    combo->setEditable(true);
    combo->setInsertPolicy(QComboBox::NoInsert);  // the history changes only through on_accept's caller
    combo->setMinimumWidth(480);
    for (const auto& h : history) {
        combo->addItem(qstr(h));
    }
    combo->setCurrentIndex(-1);
    combo->lineEdit()->setObjectName(QStringLiteral("dialog-editor"));
    combo->lineEdit()->clear();
    combo->lineEdit()->setPlaceholderText(QStringLiteral("For example: bash, htop, gimp, tar -czf out.tar.gz"));
    layout->addWidget(combo);
    auto* terminal = new QCheckBox(QStringLiteral("Run in terminal (it stays open until Enter)"), d);
    terminal->setObjectName(QStringLiteral("dialog-terminal"));
    terminal->setChecked(in_terminal);
    layout->addWidget(terminal);
    auto* box = new QDialogButtonBox(d);
    QPushButton* ok = add_button(box, QStringLiteral("Run"), "dialog-ok", QDialogButtonBox::AcceptRole);
    ok->setDefault(true);
    QPushButton* cancel = add_button(box, QStringLiteral("Cancel"), "dialog-cancel", QDialogButtonBox::RejectRole);
    layout->addWidget(box);
    QObject::connect(cancel, &QPushButton::clicked, d, &QDialog::reject);
    QObject::connect(ok, &QPushButton::clicked, d, [d, combo, terminal, on_accept = std::move(on_accept)] {
        const std::string command = utf8(combo->currentText().trimmed());
        const bool in_terminal = terminal->isChecked();
        d->accept();
        if (!command.empty()) {
            on_accept(command, in_terminal);
        }
    });
    d->open();
    combo->setFocus();
    return d;
}

QDialog* ask_target(QWidget* owner, const std::string& title, const std::string& message, const std::string& initial,
                    std::function<void(const std::string&)> on_accept) {
    QDialog* d = make(owner, title);
    auto* layout = new QVBoxLayout(d);
    layout->addWidget(text_label(message, d));
    layout->addWidget(new QLabel(QStringLiteral("To:"), d));
    auto* editor = new QLineEdit(qstr(initial), d);
    editor->setObjectName(QStringLiteral("dialog-editor"));
    editor->setMinimumWidth(480);
    layout->addWidget(editor);
    auto* box = new QDialogButtonBox(d);
    QPushButton* ok = add_button(box, QStringLiteral("OK"), "dialog-ok", QDialogButtonBox::AcceptRole);
    ok->setDefault(true);
    QPushButton* cancel = add_button(box, QStringLiteral("Cancel"), "dialog-cancel", QDialogButtonBox::RejectRole);
    layout->addWidget(box);
    QObject::connect(cancel, &QPushButton::clicked, d, &QDialog::reject);
    QObject::connect(ok, &QPushButton::clicked, d, [d, editor, on_accept = std::move(on_accept)] {
        const std::string text = utf8(editor->text().trimmed());
        d->accept();
        if (!text.empty()) {
            on_accept(text);
        }
    });
    d->open();
    editor->setFocus();
    editor->selectAll();
    return d;
}

QDialog* confirm(QWidget* owner, const std::string& title, const std::string& message, const std::string& accept_text,
                 std::function<void()> on_accept) {
    QDialog* d = make(owner, title);
    auto* layout = new QVBoxLayout(d);
    layout->addWidget(text_label(message, d));
    auto* box = new QDialogButtonBox(d);
    QPushButton* ok = add_button(box, qstr(accept_text), "dialog-ok", QDialogButtonBox::AcceptRole);
    ok->setDefault(true);
    QPushButton* cancel = add_button(box, QStringLiteral("Cancel"), "dialog-cancel", QDialogButtonBox::RejectRole);
    layout->addWidget(box);
    QObject::connect(cancel, &QPushButton::clicked, d, &QDialog::reject);
    QObject::connect(ok, &QPushButton::clicked, d, [d, on_accept = std::move(on_accept)] {
        d->accept();
        on_accept();
    });
    d->open();
    return d;
}

QDialog* move_or_copy(QWidget* owner, const std::string& what, const std::filesystem::path& target,
                      std::function<void(bool move)> on_choice) {
    QDialog* d = make(owner, "Move or copy");
    auto* layout = new QVBoxLayout(d);
    auto* header = text_label("Move " + what + " to \"" + fs_util::display_name(target) + "\"?", d);
    QFont bold = header->font();
    bold.setBold(true);
    header->setFont(bold);
    layout->addWidget(header);
    layout->addWidget(text_label("To: " + fs_util::to_utf8(target) + "\n\nChoose Copy to keep the originals where they are.", d));
    auto* box = new QDialogButtonBox(d);
    QPushButton* move = add_button(box, QStringLiteral("Move"), "dialog-move", QDialogButtonBox::AcceptRole);
    move->setDefault(true);
    QPushButton* copy = add_button(box, QStringLiteral("Copy"), "dialog-copy", QDialogButtonBox::ActionRole);
    move->setIcon(mdi::icon("mdi2f-file-move"));
    copy->setIcon(mdi::icon("mdi2c-content-copy"));
    QPushButton* cancel = add_button(box, QStringLiteral("Cancel"), "dialog-cancel", QDialogButtonBox::RejectRole);
    layout->addWidget(box);
    QObject::connect(cancel, &QPushButton::clicked, d, &QDialog::reject);
    QObject::connect(move, &QPushButton::clicked, d, [d, on_choice] {
        d->accept();
        on_choice(true);
    });
    QObject::connect(copy, &QPushButton::clicked, d, [d, on_choice = std::move(on_choice)] {
        d->accept();
        on_choice(false);
    });
    d->open();
    move->setFocus();
    return d;
}

QDialog* info(QWidget* owner, const std::string& title, const std::string& message) {
    return error(owner, title, message);  // the same box: a message and OK
}

QDialog* error(QWidget* owner, const std::string& title, const std::string& message) {
    QDialog* d = make(owner, title);
    auto* layout = new QVBoxLayout(d);
    layout->addWidget(text_label(message, d));
    auto* box = new QDialogButtonBox(d);
    QPushButton* ok = add_button(box, QStringLiteral("OK"), "dialog-ok", QDialogButtonBox::AcceptRole);
    ok->setDefault(true);
    layout->addWidget(box);
    QObject::connect(ok, &QPushButton::clicked, d, &QDialog::accept);
    d->open();
    return d;
}

QDialog* error_list(QWidget* owner, const std::string& title, const std::string& header,
                    const std::vector<std::string>& lines) {
    QDialog* d = make(owner, title);
    auto* layout = new QVBoxLayout(d);
    layout->addWidget(text_label(header, d));
    auto* area = new QPlainTextEdit(d);
    area->setObjectName(QStringLiteral("dialog-list"));
    area->setReadOnly(true);
    area->setLineWrapMode(QPlainTextEdit::NoWrap);
    std::string joined;
    for (const std::string& l : lines) {
        joined += (joined.empty() ? "" : "\n") + l;
    }
    area->setPlainText(qstr(joined));
    area->setMinimumSize(480, 160);
    layout->addWidget(area);
    auto* box = new QDialogButtonBox(d);
    QPushButton* ok = add_button(box, QStringLiteral("OK"), "dialog-ok", QDialogButtonBox::AcceptRole);
    ok->setDefault(true);
    layout->addWidget(box);
    QObject::connect(ok, &QPushButton::clicked, d, &QDialog::accept);
    d->open();
    return d;
}

}  // namespace fileem::ui::dialogs
