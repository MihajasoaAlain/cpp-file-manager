#include "IconProvider.hpp"

#include "QtPath.hpp"

#include <QApplication>
#include <QMimeType>
#include <QStyle>

namespace fm {

QIcon IconProvider::iconFor(const FileEntry& entry) {
    if (entry.isDirectory()) {
        return themed(QStringLiteral("folder"), QStringLiteral("inode-directory"), true);
    }
    if (entry.isBrokenSymlink) {
        return themed(QStringLiteral("emblem-unreadable"), QStringLiteral("dialog-warning"), false);
    }
    const QMimeType mime = mimeDatabase_.mimeTypeForFile(toQString(entry.path.filename()),
                                                         QMimeDatabase::MatchExtension);
    return themed(mime.iconName(), mime.genericIconName(), false);
}

QIcon IconProvider::themed(const QString& name, const QString& genericName, bool directory) {
    const auto cached = cache_.constFind(name);
    if (cached != cache_.constEnd()) return *cached;

    QIcon icon = QIcon::fromTheme(name);
    if (icon.isNull()) icon = QIcon::fromTheme(genericName);
    if (icon.isNull() && !directory) icon = QIcon::fromTheme(QStringLiteral("text-x-generic"));
    if (icon.isNull()) {
        icon = QApplication::style()->standardIcon(directory ? QStyle::SP_DirIcon
                                                             : QStyle::SP_FileIcon);
    }
    cache_.insert(name, icon);
    return icon;
}

} // namespace fm
