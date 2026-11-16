#pragma once
// UTF-8 std::string / path <-> QString (names are UTF-8 in the core; undecodable bytes show as U+FFFD).

#include <QString>
#include <filesystem>
#include <string>

namespace fileem::ui {

inline QString qstr(const std::string& utf8) {
    return QString::fromUtf8(utf8.data(), static_cast<qsizetype>(utf8.size()));
}

inline std::string utf8(const QString& s) {
    const QByteArray bytes = s.toUtf8();
    return std::string(bytes.constData(), static_cast<std::size_t>(bytes.size()));
}

/// The text of a menu item or button that shows a file name: "&" starts a mnemonic in Qt, so it is
/// doubled; "_" is nothing special and stays.
inline QString plain_text(const std::string& utf8_name) {
    QString s = qstr(utf8_name);
    s.replace(QLatin1Char('&'), QStringLiteral("&&"));
    return s;
}

}  // namespace fileem::ui
