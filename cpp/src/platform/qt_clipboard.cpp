// The QClipboard glue. Kept thin: all formats come from clipboard.h, which is tested without a
// clipboard. Run against a real clipboard only by hand (see CPP.md); the unit test uses Qt's
// offscreen platform, whose clipboard lives inside the process.
#include <QClipboard>
#include <QGuiApplication>
#include <QMimeData>

#include "platform/file_clipboard.h"

namespace fileem::platform {

namespace {

class QtClipboard final : public ClipboardBackend {
public:
    void set(const clipboard::Formats& formats) override {
        auto* data = new QMimeData;  // the clipboard takes ownership
        for (const auto& [mime, bytes] : formats) {
            data->setData(QString::fromUtf8(mime.data(), static_cast<qsizetype>(mime.size())),
                          QByteArray(bytes.data(), static_cast<qsizetype>(bytes.size())));
        }
        QGuiApplication::clipboard()->setMimeData(data);
    }

    clipboard::Formats get() override {
        clipboard::Formats out;
        const QMimeData* data = QGuiApplication::clipboard()->mimeData();
        if (data == nullptr) {
            return out;
        }
        for (const char* name : {clipboard::kGnomeFiles, clipboard::kUriList, clipboard::kKdeCut, clipboard::kText,
                                 clipboard::kDropEffect}) {
            const QString mime = QString::fromLatin1(name);
            if (data->hasFormat(mime)) {
                const QByteArray bytes = data->data(mime);
                out[name] = std::string(bytes.constData(), static_cast<std::size_t>(bytes.size()));
            }
        }
        return out;
    }

    void clear() override { QGuiApplication::clipboard()->clear(); }
};

}  // namespace

std::unique_ptr<ClipboardBackend> make_qt_clipboard() {
    return std::make_unique<QtClipboard>();
}

}  // namespace fileem::platform
