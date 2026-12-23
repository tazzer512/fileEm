#include "ui/rendered_view.h"

#include <QAbstractTextDocumentLayout>
#include <QImage>
#include <QPainter>
#include <QTextDocument>
#include <QTextFormat>
#include <QTextObjectInterface>
#include <algorithm>

namespace fileem::ui {

namespace {

constexpr int kPlaceholderSide = 16;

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
    return QImage::fromData(all.left(comma).trimmed().toLower().endsWith(";base64") ? QByteArray::fromBase64(data) : data);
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

}  // namespace

RenderedView::RenderedView(QWidget* parent) : QTextBrowser(parent) {
    setOpenLinks(false);
    setOpenExternalLinks(false);
    setFrameShape(QFrame::NoFrame);
    setFocusPolicy(Qt::ClickFocus);
    document()->setDocumentMargin(12);
    document()->documentLayout()->registerHandler(QTextFormat::ImageObject, new PictureHandler(this));
}

QVariant RenderedView::loadResource(int type, const QUrl& name) {
    if (type == QTextDocument::ImageResource) {
        QImage image = embedded_picture(name);
        if (image.isNull()) {
            image = QImage(1, 1, QImage::Format_ARGB32_Premultiplied);  // not null, or the file is opened after all
            image.fill(Qt::transparent);
        }
        return image;
    }
    return QByteArray("");  // a style sheet: none
}

}  // namespace fileem::ui

#include "rendered_view.moc"
