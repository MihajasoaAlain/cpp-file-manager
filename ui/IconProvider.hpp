#pragma once

#include "core/FileEntry.hpp"

#include <QHash>
#include <QIcon>
#include <QMimeDatabase>
#include <QString>

namespace fm {

/// Chooses an icon for an entry from the desktop's icon theme, by MIME type
/// guessed from the file name (no file is opened), with the widget style's
/// built-in icons as fallback. Icons are cached per icon name.
class IconProvider {
public:
    QIcon iconFor(const FileEntry& entry);

private:
    QIcon themed(const QString& name, const QString& genericName, bool directory);

    QMimeDatabase mimeDatabase_;
    QHash<QString, QIcon> cache_;
};

} // namespace fm
