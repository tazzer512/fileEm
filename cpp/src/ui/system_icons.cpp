#include "ui/system_icons.h"

#include <QDir>
#include <QFileInfo>
#include <QHash>
#include <QIcon>
#include <QSettings>

#include "core/toolbar_icons.h"

namespace fileem::ui::system_icons {

namespace {

/// The icon folders of a theme (its index.theme's Directories and ScaledDirectories), per search path that has it.
struct Theme {
    QStringList roots;  // <search path>/<theme>, those with an index.theme
    QStringList dirs;   // relative, e.g. "actions/symbolic"
};

QHash<QString, Theme>& themes_cache() {
    static QHash<QString, Theme> cache;
    return cache;
}

QHash<QString, QString>& found_cache() {
    static QHash<QString, QString> cache;
    return cache;
}

const Theme& theme(const QString& name) {
    auto& cache = themes_cache();
    auto it = cache.find(name);
    if (it != cache.end()) {
        return *it;
    }
    Theme t;
    for (const QString& path : QIcon::themeSearchPaths()) {
        const QString root = QDir(path).filePath(name);
        const QString index = QDir(root).filePath(QStringLiteral("index.theme"));
        if (!QFileInfo::exists(index)) {
            continue;
        }
        t.roots << root;
        QSettings ini(index, QSettings::IniFormat);
        ini.beginGroup(QStringLiteral("Icon Theme"));
        for (const char* key : {"Directories", "ScaledDirectories"}) {
            // a comma-separated list: QSettings reads it as a QStringList (one item without a comma)
            for (const QString& d : ini.value(QLatin1String(key)).toStringList()) {
                const QString dir = d.trimmed();
                if (!dir.isEmpty() && !t.dirs.contains(dir)) {
                    t.dirs << dir;
                }
            }
        }
    }
    return *cache.insert(name, t);
}

/// The icon's file in one theme, empty when the theme lacks it.
QString find_in(const Theme& t, const QString& name) {
    for (const QString& dir : t.dirs) {
        for (const QString& root : t.roots) {
            for (const char* ext : {".svg", ".png"}) {
                const QString candidate = QDir(root).filePath(dir + QLatin1Char('/') + name + QLatin1String(ext));
                if (QFileInfo::exists(candidate)) {
                    return candidate;
                }
            }
        }
    }
    return {};
}

}  // namespace

QString find(const QString& name, const QStringList& themes) {
    if (name.isEmpty()) {
        return {};
    }
    const QString key = themes.join(QLatin1Char('|')) + QLatin1Char('/') + name;
    auto& found = found_cache();
    if (auto it = found.find(key); it != found.end()) {
        return *it;
    }
    QString file;
    for (const QString& theme_name : themes) {
        if (!theme_name.isEmpty()) {
            file = find_in(theme(theme_name), name);
        }
        if (!file.isEmpty()) {
            break;
        }
    }
    found.insert(key, file);
    return file;
}

QStringList mac_themes() {
    const QString mac = QString::fromLatin1(toolbar_icons::kMacTheme.data(),
                                            static_cast<qsizetype>(toolbar_icons::kMacTheme.size()));
    QStringList themes{mac};
    const QString system = QIcon::themeName();
    if (!system.isEmpty() && system != mac) {
        themes << system;
    }
    return themes;
}

void clear_cache() {
    themes_cache().clear();
    found_cache().clear();
}

}  // namespace fileem::ui::system_icons
