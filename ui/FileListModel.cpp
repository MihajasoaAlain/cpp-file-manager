#include "FileListModel.hpp"

#include "QtPath.hpp"
#include "core/FileMetadata.hpp"

#include <QDateTime>
#include <QFont>
#include <QLocale>

#include <algorithm>
#include <chrono>

namespace fm {

FileListModel::FileListModel(QObject* parent) : QAbstractTableModel(parent) {}

int FileListModel::rowCount(const QModelIndex& parent) const {
    return parent.isValid() ? 0 : static_cast<int>(entries_.size());
}

int FileListModel::columnCount(const QModelIndex& parent) const {
    return parent.isValid() ? 0 : ColumnCount;
}

QString FileListModel::typeText(const FileEntry& entry) const {
    if (entry.isBrokenSymlink) return tr("Broken link");
    if (entry.isSymlink) return tr("Link");
    if (entry.isDirectory()) return tr("Folder");
    if (entry.type == FileType::Other) return tr("Special file");
    if (entry.extension.empty()) return tr("File");
    return tr("%1 file").arg(QString::fromStdString(entry.extension).toUpper());
}

QVariant FileListModel::data(const QModelIndex& index, int role) const {
    if (!index.isValid() || index.row() < 0 || index.row() >= rowCount()) return {};
    const FileEntry& entry = entries_[static_cast<std::size_t>(index.row())];

    switch (role) {
    case Qt::DisplayRole:
        switch (index.column()) {
        case Name:
            return toQString(entry.path.filename());
        case Size:
            // A directory's own size says nothing useful about its contents.
            return entry.isDirectory()
                       ? QString()
                       : QString::fromStdString(FileMetadata::formatSize(entry.size));
        case Type:
            return showLocation_ ? toQString(entry.path.parent_path()) : typeText(entry);
        case Modified: {
            if (entry.modified == std::chrono::system_clock::time_point{}) return QString();
            const auto seconds = std::chrono::duration_cast<std::chrono::seconds>(
                                     entry.modified.time_since_epoch())
                                     .count();
            return QLocale().toString(QDateTime::fromSecsSinceEpoch(seconds), QLocale::ShortFormat);
        }
        default:
            return {};
        }
    case Qt::DecorationRole:
        return index.column() == Name ? QVariant(icons_.iconFor(entry)) : QVariant();
    case Qt::ToolTipRole:
        return toQString(entry.path);
    case Qt::FontRole:
        if (index.column() == Name && entry.isSymlink) {
            QFont font;
            font.setItalic(true);
            return font;
        }
        return {};
    case Qt::TextAlignmentRole:
        if (index.column() == Size) return int(Qt::AlignRight | Qt::AlignVCenter);
        return {};
    case PathRole:
        return toQString(entry.path);
    case IsDirRole:
        return entry.isDirectory();
    default:
        return {};
    }
}

QVariant FileListModel::headerData(int section, Qt::Orientation orientation, int role) const {
    if (orientation != Qt::Horizontal || role != Qt::DisplayRole) return {};
    switch (section) {
    case Name: return tr("Name");
    case Size: return tr("Size");
    case Type: return showLocation_ ? tr("Location") : tr("Type");
    case Modified: return tr("Modified");
    default: return {};
    }
}

Qt::ItemFlags FileListModel::flags(const QModelIndex& index) const {
    if (!index.isValid()) return Qt::NoItemFlags;
    return Qt::ItemIsEnabled | Qt::ItemIsSelectable;
}

void FileListModel::sort(int column, Qt::SortOrder order) {
    switch (column) {
    case Size: options_.sortKey = SortKey::Size; break;
    case Type: options_.sortKey = SortKey::Type; break;
    case Modified: options_.sortKey = SortKey::Modified; break;
    default: options_.sortKey = SortKey::Name; break;
    }
    options_.ascending = order == Qt::AscendingOrder;

    emit layoutAboutToBeChanged({}, QAbstractItemModel::VerticalSortHint);
    // Persistent indexes (the selection) must follow their entries.
    const QModelIndexList before = persistentIndexList();
    std::vector<std::filesystem::path> paths;
    paths.reserve(static_cast<std::size_t>(before.size()));
    for (const QModelIndex& idx : before) paths.push_back(entryAt(idx.row()).path);

    FileExplorer::sort(entries_, options_);

    QModelIndexList after;
    after.reserve(before.size());
    for (qsizetype i = 0; i < before.size(); ++i) {
        after.append(index(rowForPath(paths[static_cast<std::size_t>(i)]), before[i].column()));
    }
    changePersistentIndexList(before, after);
    emit layoutChanged({}, QAbstractItemModel::VerticalSortHint);
}

void FileListModel::setEntries(std::vector<FileEntry> entries) {
    beginResetModel();
    entries_ = std::move(entries);
    endResetModel();
}

void FileListModel::appendEntries(const std::vector<FileEntry>& entries) {
    if (entries.empty()) return;
    const int first = rowCount();
    beginInsertRows({}, first, first + static_cast<int>(entries.size()) - 1);
    entries_.insert(entries_.end(), entries.begin(), entries.end());
    endInsertRows();
}

int FileListModel::rowForPath(const std::filesystem::path& path) const {
    const auto it = std::find_if(entries_.begin(), entries_.end(),
                                 [&](const FileEntry& e) { return e.path == path; });
    return it == entries_.end() ? -1 : static_cast<int>(it - entries_.begin());
}

void FileListModel::setShowLocation(bool show) {
    if (showLocation_ == show) return;
    showLocation_ = show;
    emit headerDataChanged(Qt::Horizontal, Type, Type);
    if (!entries_.empty()) {
        emit dataChanged(index(0, Type), index(rowCount() - 1, Type), {Qt::DisplayRole});
    }
}

} // namespace fm
