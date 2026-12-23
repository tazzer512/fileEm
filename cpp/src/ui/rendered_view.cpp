#include "ui/rendered_view.h"

#include "img/qt_decoder.h"

#include <QAbstractTextDocumentLayout>
#include <QImage>
#include <QPainter>
#include <QPointer>
#include <QTextCursor>
#include <QTextDocument>
#include <QTextFormat>
#include <QTextObjectInterface>
#include <algorithm>

namespace fileem::ui {

namespace {

constexpr int kPlaceholderSide = 16;
constexpr int kPictureSide = 4096;
constexpr std::size_t kMostDrawn = 5000;

/// The picture in a "data:" address; null when there is none.
QImage embedded_picture(const QUrl& url) {
    if (url.scheme() != QStringLiteral("data")) {
        return {};
    }
    const QByteArray all = url.toEncoded(QUrl::RemoveScheme);
    const auto comma = all.indexOf(',');
    if (comma < 0) {
        return {};
    }
    const QByteArray data = QByteArray::fromPercentEncoding(all.mid(comma + 1));
    const QByteArray bytes =
        all.left(comma).trimmed().toLower().endsWith(";base64") ? QByteArray::fromBase64(data) : data;
    // on the UI thread: drawings stay small
    return img::picture_of({reinterpret_cast<const std::uint8_t*>(bytes.constData()), static_cast<std::size_t>(bytes.size())},
                           kPictureSide, kMostDrawn);
}

/// Draws the pictures of a document in place of Qt's own handler, which opens a picture's address as a file when it has
/// no data for it, and looks for an "@2x" file next to it on a high-density screen.
class PictureHandler : public QObject, public QTextObjectInterface {
    Q_OBJECT
    Q_INTERFACES(QTextObjectInterface)

public:
    using QObject::QObject;

    QSizeF intrinsicSize(QTextDocument* doc, int, const QTextFormat& format) override {
        const QTextImageFormat f = format.toImageFormat();
        const QImage image = picture(doc, f);
        if (image.isNull()) {
            return {kPlaceholderSide, kPlaceholderSide};
        }
        QSizeF size = image.size();
        if (f.width() > 0 && f.height() > 0) {
            size = QSizeF(f.width(), f.height());
        } else if (f.width() > 0) {
            size *= f.width() / size.width();
        } else if (f.height() > 0) {
            size *= f.height() / size.height();
        }
        const double room = doc->pageSize().width() - 2 * doc->documentMargin();
        if (room > 0 && size.width() > room) {
            size *= room / size.width();
        }
        return size;
    }

    void drawObject(QPainter* painter, const QRectF& rect, QTextDocument* doc, int, const QTextFormat& format) override {
        const QImage image = picture(doc, format.toImageFormat());
        if (!image.isNull()) {
            painter->setRenderHint(QPainter::SmoothPixmapTransform);
            painter->drawImage(rect, image);
            return;
        }
        // a picture that isn't loaded: a frame where it would be
        painter->save();
        painter->setOpacity(0.5);
        painter->setBrush(Qt::NoBrush);
        painter->drawRect(rect.adjusted(1.5, 1.5, -1.5, -1.5));
        painter->restore();
    }

private:
    static QImage picture(QTextDocument* doc, const QTextImageFormat& format) {
        const QUrl url(format.name());
        // asked for only when it is in the text; the document keeps the decoded picture
        return url.scheme() == QStringLiteral("data") ? doc->resource(QTextDocument::ImageResource, url).value<QImage>()
                                                      : QImage();
    }
};

/// What a document gets for the address of something in it: never null, or Qt opens that file after all.
QVariant harmless_resource(int type, const QUrl& name) {
    if (type == QTextDocument::ImageResource) {
        QImage image = embedded_picture(name);
        if (image.isNull()) {
            image = QImage(1, 1, QImage::Format_ARGB32_Premultiplied);
            image.fill(Qt::transparent);
        }
        return image;
    }
    return QByteArray("");  // a style sheet: none
}

/// A document that opens nothing, also while no view shows it (then Qt asks the document itself).
class SafeDocument : public QTextDocument {
public:
    using QTextDocument::QTextDocument;

protected:
    QVariant loadResource(int type, const QUrl& name) override { return harmless_resource(type, name); }
};

}  // namespace

RenderedView::RenderedView(QWidget* parent) : QTextBrowser(parent) {
    setOpenLinks(false);
    setOpenExternalLinks(false);
    setFrameShape(QFrame::NoFrame);
    setFocusPolicy(Qt::ClickFocus);
    show_new(new SafeDocument(this));
}

QVariant RenderedView::loadResource(int type, const QUrl& name) {
    return harmless_resource(type, name);
}

void RenderedView::show_new(QTextDocument* made) {
    const QPointer<QTextDocument> old = document();
    made->setDefaultFont(old->defaultFont());
    made->setDocumentMargin(12);
    made->documentLayout()->registerHandler(QTextFormat::ImageObject, new PictureHandler(made));
    setDocument(made);  // deletes the document the view came with, but none of ours
    delete old.data();
}

void RenderedView::show_markdown(const QString& source) {
    auto* made = new SafeDocument(this);
    made->setUndoRedoEnabled(false);
    if (source.size() <= MAX_RENDERED) {
        made->setMarkdown(source, QTextDocument::MarkdownDialectGitHub);
    } else {
        // cut between two paragraphs, when there is a place
        qsizetype end = source.lastIndexOf(QStringLiteral("\n\n"), MAX_RENDERED);
        if (end < MAX_RENDERED / 2) {
            end = MAX_RENDERED;
        }
        made->setMarkdown(source.left(end), QTextDocument::MarkdownDialectGitHub);
        QTextCursor cursor(made);
        cursor.movePosition(QTextCursor::End);
        cursor.insertBlock(QTextBlockFormat(), QTextCharFormat());
        cursor.insertText(QStringLiteral("\u2026 (only the start of this long document is shown rendered; show it as text to "
                                         "read all of it)"));
    }
    show_new(made);
}

void RenderedView::show_html(const QString& html) {
    auto* made = new SafeDocument(this);
    made->setUndoRedoEnabled(false);
    made->setHtml(html);
    show_new(made);
}

}  // namespace fileem::ui

#include "rendered_view.moc"
