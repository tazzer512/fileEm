#include "ui/base64_window.h"

#include <QApplication>
#include <QClipboard>
#include <QFontDatabase>
#include <QHBoxLayout>
#include <QShortcut>
#include <QStringDecoder>
#include <QVBoxLayout>

#include "core/base64.h"
#include "core/sha.h"
#include "ui/keep_above.h"

namespace fileem::ui {

Base64Window::Base64Window(QWidget* owner) : QWidget(nullptr) {
    setObjectName(QStringLiteral("base64-window"));
    setWindowTitle(QStringLiteral("Base64"));
    if (owner != nullptr) {
        setWindowIcon(owner->windowIcon());
        new KeepAbove(owner, this);
    }
    setAttribute(Qt::WA_QuitOnClose, false);
    setAttribute(Qt::WA_DeleteOnClose);

    const QFont mono = QFontDatabase::systemFont(QFontDatabase::FixedFont);
    auto* in_label = new QLabel(QStringLiteral("Text or Base64:"), this);
    input_ = new QPlainTextEdit(this);
    input_->setObjectName(QStringLiteral("base64-input"));
    input_->setFont(mono);
    input_->setTabChangesFocus(true);
    in_label->setBuddy(input_);

    auto* encode_button = new QPushButton(QStringLiteral("&Encode"), this);
    encode_button->setObjectName(QStringLiteral("base64-encode"));
    auto* decode_button = new QPushButton(QStringLiteral("&Decode"), this);
    decode_button->setObjectName(QStringLiteral("base64-decode"));
    url_safe_ = new QCheckBox(QStringLiteral("&URL-safe (- and _, no padding)"), this);
    url_safe_->setObjectName(QStringLiteral("base64-url"));
    auto* actions = new QHBoxLayout;
    actions->addWidget(encode_button);
    actions->addWidget(decode_button);
    actions->addWidget(url_safe_);
    actions->addStretch(1);

    auto* out_label = new QLabel(QStringLiteral("Result:"), this);
    output_ = new QPlainTextEdit(this);
    output_->setObjectName(QStringLiteral("base64-output"));
    output_->setFont(mono);
    output_->setReadOnly(true);
    output_->setTabChangesFocus(true);
    status_ = new QLabel(this);
    status_->setObjectName(QStringLiteral("base64-status"));
    status_->setTextFormat(Qt::PlainText);
    status_->setWordWrap(true);

    auto* copy_button = new QPushButton(QStringLiteral("&Copy result"), this);
    copy_button->setObjectName(QStringLiteral("base64-copy"));
    auto* use_button = new QPushButton(QStringLiteral("Use as &input"), this);
    use_button->setObjectName(QStringLiteral("base64-use"));
    auto* close_button = new QPushButton(QStringLiteral("Close"), this);
    close_button->setObjectName(QStringLiteral("base64-close"));
    auto* bottom = new QHBoxLayout;
    bottom->addWidget(status_, 1);
    bottom->addWidget(copy_button);
    bottom->addWidget(use_button);
    bottom->addWidget(close_button);

    auto* column = new QVBoxLayout(this);
    column->addWidget(in_label);
    column->addWidget(input_, 1);
    column->addLayout(actions);
    column->addWidget(out_label);
    column->addWidget(output_, 1);
    column->addLayout(bottom);
    resize(560, 420);

    connect(encode_button, &QPushButton::clicked, this, &Base64Window::encode);
    connect(decode_button, &QPushButton::clicked, this, &Base64Window::decode);
    connect(copy_button, &QPushButton::clicked, this, [this] {
        QApplication::clipboard()->setText(output_->toPlainText());
    });
    connect(use_button, &QPushButton::clicked, this, &Base64Window::use_result);
    connect(close_button, &QPushButton::clicked, this, &QWidget::close);
    auto* escape = new QShortcut(QKeySequence(Qt::Key_Escape), this);
    connect(escape, &QShortcut::activated, this, &QWidget::close);
    input_->setFocus();
}

QPushButton* Base64Window::button(const QString& object_name) const {
    return findChild<QPushButton*>(object_name);
}

void Base64Window::encode() {
    const QByteArray utf8 = input_->toPlainText().toUtf8();
    const std::string coded = base64::encode(std::string_view(utf8.constData(), static_cast<std::size_t>(utf8.size())),
                                             url_safe_->isChecked());
    show_result(QString::fromStdString(coded),
                QStringLiteral("%1 bytes encoded into %2 characters").arg(utf8.size()).arg(coded.size()), false);
}

void Base64Window::decode() {
    const QByteArray text = input_->toPlainText().toUtf8();
    const std::string_view view(text.constData(), static_cast<std::size_t>(text.size()));
    const auto bytes = base64::decode(view);
    if (!bytes) {
        const std::size_t at = base64::first_problem(view).value_or(view.size());
        QString why;
        if (at >= view.size()) {
            why = QStringLiteral("This isn't Base64: its length doesn't fit (a character too many or too few).");
        } else {
            // the character as the user sees it, and its position counted in characters
            const QString before = QString::fromUtf8(text.constData(), static_cast<qsizetype>(at));
            const QString rest = QString::fromUtf8(text.constData() + at, text.size() - static_cast<qsizetype>(at));
            why = QStringLiteral("This isn't Base64: “%1” at character %2 can't be in it.")
                      .arg(rest.left(rest.isEmpty() ? 0 : (rest.at(0).isHighSurrogate() ? 2 : 1)))
                      .arg(before.size() + 1);
        }
        show_result(QString(), why, true);
        return;
    }
    const QByteArray raw(reinterpret_cast<const char*>(bytes->data()), static_cast<qsizetype>(bytes->size()));
    QStringDecoder utf8(QStringDecoder::Utf8, QStringDecoder::Flag::Stateless);
    const QString decoded = utf8.decode(raw);
    bool binary = utf8.hasError();
    for (const QChar c : decoded) {
        if (c.unicode() < 0x20 && c != u'\n' && c != u'\r' && c != u'\t') {
            binary = true;  // control characters: bytes, not text
            break;
        }
    }
    if (binary) {
        show_result(QString::fromStdString(sha::hex(*bytes, ' ')),
                    QStringLiteral("%1 bytes, not text: shown as hex").arg(bytes->size()), false);
    } else {
        show_result(decoded, QStringLiteral("%1 bytes of text").arg(bytes->size()), false);
    }
}

void Base64Window::use_result() {
    input_->setPlainText(output_->toPlainText());
    output_->clear();
    status_->clear();
    input_->setFocus();
}

void Base64Window::show_result(const QString& text, const QString& status, bool error) {
    output_->setPlainText(text);
    status_->setText(status);
    status_->setProperty("error", error);
}

}  // namespace fileem::ui
