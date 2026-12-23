#pragma once
// The colours of the preview's text.
#include <QColor>
#include <QSyntaxHighlighter>
#include <QTextCharFormat>
#include <algorithm>
#include <array>
#include <string_view>
#include <vector>

#include "core/preview_lines.h"
#include "core/syntax.h"
#include "ui/mdi.h"

namespace fileem::ui {

/// Colours the text: a log file's lines by their level (core/preview_lines log_level), or a language's syntax
/// (core/syntax, its line state kept in the block state), in the theme's colours.
class TextHighlighter : public QSyntaxHighlighter {
public:
    explicit TextHighlighter(QTextDocument* doc) : QSyntaxHighlighter(doc) {}

    /// What to colour: `log` lines by level, else `language`'s syntax; nothing while off.
    void configure(bool on, bool log, const syntax::Language* language) {
        on = on && (log || language != nullptr);
        if (on == on_ && log == log_ && language == language_) {
            return;
        }
        on_ = on;
        log_ = log;
        language_ = language;
        rehighlight();
    }

    static QColor colour(preview::LogLevel level) {
        switch (level) {
            case preview::LogLevel::Error:
                return mdi::color("log-error");
            case preview::LogLevel::Warning:
                return mdi::color("log-warning");
            case preview::LogLevel::Debug:
                return mdi::color("log-debug");
            case preview::LogLevel::None:
                break;
        }
        return {};
    }

    static QTextCharFormat format(syntax::Kind kind) {
        static constexpr std::array<const char*, 10> TOKENS{
            "syntax-comment", "syntax-string", "syntax-number",    "syntax-keyword", "syntax-literal",
            "syntax-key",     "syntax-tag",    "syntax-attribute", "syntax-section", "syntax-meta"};
        QTextCharFormat f;
        f.setForeground(mdi::color(TOKENS.at(static_cast<std::size_t>(kind))));
        if (kind == syntax::Kind::Comment) {
            f.setFontItalic(true);
        }
        return f;
    }

protected:
    void highlightBlock(const QString& line) override {
        if (!on_) {
            setCurrentBlockState(-1);
            return;
        }
        if (log_) {
            const QColor c = colour(preview::log_level(line.toStdString()));
            if (c.isValid()) {
                setFormat(0, static_cast<int>(line.size()), c);
            }
            return;
        }
        const int before = std::max(0, previousBlockState());
        spans_.clear();
        const std::u16string_view text(reinterpret_cast<const char16_t*>(line.utf16()),
                                        static_cast<std::size_t>(line.size()));
        setCurrentBlockState(syntax::highlight(*language_, text, before, spans_));
        for (const syntax::Span& s : spans_) {
            setFormat(static_cast<int>(s.start), static_cast<int>(s.length), format(s.kind));
        }
    }

private:
    bool on_ = false;
    bool log_ = false;
    const syntax::Language* language_ = nullptr;
    std::vector<syntax::Span> spans_;
};

}  // namespace fileem::ui
