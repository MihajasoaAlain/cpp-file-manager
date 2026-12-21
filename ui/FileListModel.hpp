#pragma once

#include "IconProvider.hpp"
#include "core/FileEntry.hpp"
#include "core/FileExplorer.hpp"

#include <QAbstractTableModel>

#include <filesystem>
#include <vector>

namespace fm {

/// Presents a list of FileEntry values to Qt's views. It holds no logic of
/// its own: listing and ordering are done by the engine, the model only
/// formats.
class FileListModel : public QAbstractTableModel {
    Q_OBJECT

public:
    enum Column { Name, Size, Type, Modified, ColumnCount };
    enum Roles { PathRole = Qt::UserRole + 1, IsDirRole };

    explicit FileListModel(QObject* parent = nullptr);

    int rowCount(const QModelIndex& parent = {}) const override;
    int columnCount(const QModelIndex& parent = {}) const override;
    QVariant data(const QModelIndex& index, int role = Qt::DisplayRole) const override;
    QVariant headerData(int section, Qt::Orientation orientation,
                        int role = Qt::DisplayRole) const override;
    Qt::ItemFlags flags(const QModelIndex& index) const override;

    /// Re-orders the entries with FileExplorer::sort. Called by the views
    /// when a header section is clicked.
    void sort(int column, Qt::SortOrder order = Qt::AscendingOrder) override;

    /// Replaces the contents. The entries are shown in the given order.
    void setEntries(std::vector<FileEntry> entries);
    /// Appends without re-sorting; used while search results stream in.
    void appendEntries(const std::vector<FileEntry>& entries);

    const std::vector<FileEntry>& entries() const { return entries_; }
    const FileEntry& entryAt(int row) const { return entries_.at(static_cast<std::size_t>(row)); }
    int rowForPath(const std::filesystem::path& path) const; ///< -1 when absent

    /// Sort key and direction used by sort(); showHidden is ignored here.
    const ListOptions& sortOptions() const { return options_; }
    void setSortOptions(const ListOptions& options) { options_ = options; }

    /// In search results the Type column shows the containing folder.
    void setShowLocation(bool show);
    bool showLocation() const { return showLocation_; }

private:
    QString typeText(const FileEntry& entry) const;

    std::vector<FileEntry> entries_;
    ListOptions options_;
    bool showLocation_ = false;
    mutable IconProvider icons_;
};

} // namespace fm
