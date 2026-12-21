#include "FileListModel.hpp"

#include "core/FileExplorer.hpp"
#include "TempDir.hpp"

#include "QtPrinters.hpp"

#include <gtest/gtest.h>

#include <QFont>
#include <QSignalSpy>

using fm::FileListModel;
using fm::test::TempDir;

namespace {

std::vector<fm::FileEntry> listing(const TempDir& tmp) {
    auto r = fm::FileExplorer().list(tmp.path(), {});
    EXPECT_TRUE(r.ok());
    return r.ok() ? r.value() : std::vector<fm::FileEntry>{};
}

QString text(const FileListModel& m, int row, int column) {
    return m.data(m.index(row, column), Qt::DisplayRole).toString();
}

} // namespace

TEST(FileListModelTest, ExposesRowsAndColumns) {
    TempDir tmp;
    tmp.mkdir("docs");
    tmp.writeFile("notes.txt", std::string(1536, 'x'));
    tmp.writeFile("Makefile", "all:");

    FileListModel model;
    EXPECT_EQ(model.rowCount(), 0);
    model.setEntries(listing(tmp));

    EXPECT_EQ(model.rowCount(), 3);
    EXPECT_EQ(model.columnCount(), FileListModel::ColumnCount);
    EXPECT_EQ(model.rowCount(model.index(0, 0)), 0) << "a flat list has no children";

    EXPECT_EQ(text(model, 0, FileListModel::Name), "docs");
    EXPECT_EQ(text(model, 0, FileListModel::Size), "");
    EXPECT_EQ(text(model, 0, FileListModel::Type), "Folder");

    EXPECT_EQ(text(model, 1, FileListModel::Name), "Makefile");
    EXPECT_EQ(text(model, 1, FileListModel::Size), "4 B");
    EXPECT_EQ(text(model, 1, FileListModel::Type), "File");

    EXPECT_EQ(text(model, 2, FileListModel::Name), "notes.txt");
    EXPECT_EQ(text(model, 2, FileListModel::Size), "1.5 KiB");
    EXPECT_EQ(text(model, 2, FileListModel::Type), "TXT file");
    EXPECT_FALSE(text(model, 2, FileListModel::Modified).isEmpty());
}

TEST(FileListModelTest, ExposesHeaders) {
    FileListModel model;
    EXPECT_EQ(model.headerData(FileListModel::Name, Qt::Horizontal).toString(), "Name");
    EXPECT_EQ(model.headerData(FileListModel::Size, Qt::Horizontal).toString(), "Size");
    EXPECT_EQ(model.headerData(FileListModel::Type, Qt::Horizontal).toString(), "Type");
    EXPECT_EQ(model.headerData(FileListModel::Modified, Qt::Horizontal).toString(), "Modified");
}

TEST(FileListModelTest, ExposesPathAndDirectoryRoles) {
    TempDir tmp;
    tmp.mkdir("docs");
    tmp.writeFile("file");
    FileListModel model;
    model.setEntries(listing(tmp));

    EXPECT_EQ(model.data(model.index(0, 0), FileListModel::PathRole).toString(),
              QString::fromStdString((tmp / "docs").string()));
    EXPECT_TRUE(model.data(model.index(0, 0), FileListModel::IsDirRole).toBool());
    EXPECT_FALSE(model.data(model.index(1, 0), FileListModel::IsDirRole).toBool());
    EXPECT_EQ(model.entryAt(1).path, tmp / "file");
}

TEST(FileListModelTest, FindsRowsByPath) {
    TempDir tmp;
    tmp.writeFile("a");
    tmp.writeFile("b");
    FileListModel model;
    model.setEntries(listing(tmp));
    EXPECT_EQ(model.rowForPath(tmp / "b"), 1);
    EXPECT_EQ(model.rowForPath(tmp / "ghost"), -1);
}

TEST(FileListModelTest, ResetsOnNewEntries) {
    TempDir tmp;
    tmp.writeFile("a");
    FileListModel model;
    QSignalSpy spy(&model, &QAbstractItemModel::modelReset);
    model.setEntries(listing(tmp));
    EXPECT_EQ(spy.count(), 1);
}

TEST(FileListModelTest, InvalidIndexesYieldNothing) {
    FileListModel model;
    EXPECT_FALSE(model.data(QModelIndex(), Qt::DisplayRole).isValid());
    EXPECT_FALSE(model.data(model.index(5, 0), Qt::DisplayRole).isValid());
}

TEST(FileListModelTest, SymlinksAreItalicAndDescribed) {
    TempDir tmp;
    tmp.writeFile("target.txt");
    std::filesystem::create_symlink("target.txt", tmp / "alias");
    std::filesystem::create_symlink("nowhere", tmp / "broken");
    FileListModel model;
    model.setEntries(listing(tmp));

    ASSERT_EQ(text(model, 0, FileListModel::Name), "alias");
    EXPECT_TRUE(model.data(model.index(0, 0), Qt::FontRole).value<QFont>().italic());
    EXPECT_EQ(text(model, 0, FileListModel::Type), "Link");
    EXPECT_EQ(text(model, 1, FileListModel::Type), "Broken link");
    EXPECT_FALSE(model.data(model.index(2, 0), Qt::FontRole).isValid());
}

TEST(FileListModelTest, SortsThroughTheCore) {
    TempDir tmp;
    tmp.writeFile("small", "1");
    tmp.writeFile("large", std::string(100, 'x'));
    tmp.mkdir("zdir");
    FileListModel model;
    model.setEntries(listing(tmp));

    QSignalSpy layout(&model, &QAbstractItemModel::layoutChanged);
    model.sort(FileListModel::Size, Qt::DescendingOrder);
    EXPECT_EQ(layout.count(), 1);
    EXPECT_EQ(text(model, 0, FileListModel::Name), "zdir") << "folders stay first";
    EXPECT_EQ(text(model, 1, FileListModel::Name), "large");
    EXPECT_EQ(text(model, 2, FileListModel::Name), "small");
    EXPECT_EQ(model.sortOptions().sortKey, fm::SortKey::Size);
    EXPECT_FALSE(model.sortOptions().ascending);
}

TEST(FileListModelTest, LocationColumnReplacesTypeInSearchResults) {
    TempDir tmp;
    tmp.writeFile("sub/found.txt");
    FileListModel model;
    model.setShowLocation(true);
    model.setEntries({fm::makeEntry(tmp / "sub/found.txt")});

    EXPECT_EQ(model.headerData(FileListModel::Type, Qt::Horizontal).toString(), "Location");
    EXPECT_EQ(text(model, 0, FileListModel::Type), QString::fromStdString((tmp / "sub").string()));
}
