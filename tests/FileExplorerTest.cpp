#include "core/FileExplorer.hpp"

#include "TempDir.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <string>
#include <vector>

namespace fs = std::filesystem;
using fm::ErrorCode;
using fm::FileExplorer;
using fm::FileType;
using fm::ListOptions;
using fm::SortKey;
using fm::test::TempDir;

namespace {

std::vector<std::string> names(const std::vector<fm::FileEntry>& entries) {
    std::vector<std::string> out;
    for (const auto& e : entries) out.push_back(e.name);
    return out;
}

std::vector<std::string> listNames(const fs::path& dir, const ListOptions& opts = {}) {
    auto r = FileExplorer().list(dir, opts);
    EXPECT_TRUE(r.ok());
    return r.ok() ? names(r.value()) : std::vector<std::string>{};
}

using Names = std::vector<std::string>;

} // namespace

TEST(FileExplorerTest, ListsFilesAndDirectories) {
    TempDir tmp;
    tmp.writeFile("notes.TXT", "hello");
    tmp.mkdir("docs");

    auto r = FileExplorer().list(tmp.path(), {});
    ASSERT_TRUE(r.ok());
    ASSERT_EQ(r.value().size(), 2u);

    const auto& dir = r.value()[0];
    EXPECT_EQ(dir.name, "docs");
    EXPECT_EQ(dir.type, FileType::Directory);
    EXPECT_TRUE(dir.isDirectory());
    EXPECT_EQ(dir.size, 0u);
    EXPECT_EQ(dir.path, tmp / "docs");

    const auto& file = r.value()[1];
    EXPECT_EQ(file.name, "notes.TXT");
    EXPECT_EQ(file.type, FileType::Regular);
    EXPECT_EQ(file.size, 5u);
    EXPECT_EQ(file.extension, "txt");
    EXPECT_FALSE(file.isSymlink);
    const auto age = std::chrono::system_clock::now() - file.modified;
    EXPECT_LT(age, std::chrono::minutes(5));
    EXPECT_GT(age, -std::chrono::minutes(5));
}

TEST(FileExplorerTest, EmptyDirectoryGivesEmptyList) {
    TempDir tmp;
    auto r = FileExplorer().list(tmp.path(), {});
    ASSERT_TRUE(r.ok());
    EXPECT_TRUE(r.value().empty());
}

TEST(FileExplorerTest, HidesDotFilesUnlessAsked) {
    TempDir tmp;
    tmp.writeFile(".secret");
    tmp.writeFile("visible");
    tmp.mkdir(".config");

    EXPECT_EQ(listNames(tmp.path()), (Names{"visible"}));

    ListOptions all;
    all.showHidden = true;
    EXPECT_EQ(listNames(tmp.path(), all), (Names{".config", ".secret", "visible"}));

    auto r = FileExplorer().list(tmp.path(), all);
    ASSERT_TRUE(r.ok());
    EXPECT_TRUE(r.value()[0].isHidden);
    EXPECT_FALSE(r.value()[2].isHidden);
}

TEST(FileExplorerTest, SortsByNameIgnoringCase) {
    TempDir tmp;
    tmp.writeFile("banana");
    tmp.writeFile("Apple");
    tmp.writeFile("cherry");

    EXPECT_EQ(listNames(tmp.path()), (Names{"Apple", "banana", "cherry"}));

    ListOptions desc;
    desc.ascending = false;
    EXPECT_EQ(listNames(tmp.path(), desc), (Names{"cherry", "banana", "Apple"}));
}

TEST(FileExplorerTest, SortsBySize) {
    TempDir tmp;
    tmp.writeFile("big", std::string(300, 'x'));
    tmp.writeFile("small", "x");
    tmp.writeFile("medium", std::string(20, 'x'));

    ListOptions o;
    o.sortKey = SortKey::Size;
    EXPECT_EQ(listNames(tmp.path(), o), (Names{"small", "medium", "big"}));
    o.ascending = false;
    EXPECT_EQ(listNames(tmp.path(), o), (Names{"big", "medium", "small"}));
}

TEST(FileExplorerTest, SortsByTypeThenName) {
    TempDir tmp;
    tmp.writeFile("b.txt");
    tmp.writeFile("a.txt");
    tmp.writeFile("z.cpp");
    tmp.writeFile("noext");

    ListOptions o;
    o.sortKey = SortKey::Type;
    EXPECT_EQ(listNames(tmp.path(), o), (Names{"noext", "z.cpp", "a.txt", "b.txt"}));
}

TEST(FileExplorerTest, SortsByModificationTime) {
    TempDir tmp;
    const auto now = fs::file_time_type::clock::now();
    fs::last_write_time(tmp.writeFile("old"), now - std::chrono::hours(48));
    fs::last_write_time(tmp.writeFile("recent"), now - std::chrono::hours(1));
    fs::last_write_time(tmp.writeFile("middle"), now - std::chrono::hours(24));

    ListOptions o;
    o.sortKey = SortKey::Modified;
    EXPECT_EQ(listNames(tmp.path(), o), (Names{"old", "middle", "recent"}));
    o.ascending = false;
    EXPECT_EQ(listNames(tmp.path(), o), (Names{"recent", "middle", "old"}));
}

TEST(FileExplorerTest, KeepsDirectoriesFirstInBothDirections) {
    TempDir tmp;
    tmp.writeFile("a-file");
    tmp.mkdir("z-dir");
    tmp.mkdir("m-dir");

    EXPECT_EQ(listNames(tmp.path()), (Names{"m-dir", "z-dir", "a-file"}));

    ListOptions desc;
    desc.ascending = false;
    EXPECT_EQ(listNames(tmp.path(), desc), (Names{"z-dir", "m-dir", "a-file"}));

    ListOptions mixed;
    mixed.directoriesFirst = false;
    EXPECT_EQ(listNames(tmp.path(), mixed), (Names{"a-file", "m-dir", "z-dir"}));
}

TEST(FileExplorerTest, MissingDirectoryIsNotFound) {
    TempDir tmp;
    auto r = FileExplorer().list(tmp / "nope", {});
    ASSERT_FALSE(r.ok());
    EXPECT_EQ(r.error().code, ErrorCode::NotFound);
    EXPECT_EQ(r.error().path, tmp / "nope");
}

TEST(FileExplorerTest, DirectoryRemovedAfterCreationIsNotFound) {
    fs::path gone;
    {
        TempDir tmp;
        gone = tmp.mkdir("soon-gone");
        ASSERT_TRUE(FileExplorer().list(gone, {}).ok());
    }
    auto r = FileExplorer().list(gone, {});
    ASSERT_FALSE(r.ok());
    EXPECT_EQ(r.error().code, ErrorCode::NotFound);
}

TEST(FileExplorerTest, ListingAFileIsNotADirectory) {
    TempDir tmp;
    auto r = FileExplorer().list(tmp.writeFile("file"), {});
    ASSERT_FALSE(r.ok());
    EXPECT_EQ(r.error().code, ErrorCode::NotADirectory);
}

TEST(FileExplorerTest, UnreadableDirectoryIsPermissionDenied) {
    if (TempDir::runningAsRoot()) GTEST_SKIP() << "root ignores permissions";
    TempDir tmp;
    const auto locked = tmp.mkdir("locked");
    fs::permissions(locked, fs::perms::none);

    auto r = FileExplorer().list(locked, {});
    ASSERT_FALSE(r.ok());
    EXPECT_EQ(r.error().code, ErrorCode::PermissionDenied);
}

TEST(FileExplorerTest, SymlinkToDirectoryBehavesLikeADirectory) {
    TempDir tmp;
    tmp.mkdir("target");
    fs::create_directory_symlink(tmp / "target", tmp / "link");

    auto r = FileExplorer().list(tmp.path(), {});
    ASSERT_TRUE(r.ok());
    ASSERT_EQ(names(r.value()), (Names{"link", "target"}));
    EXPECT_TRUE(r.value()[0].isSymlink);
    EXPECT_FALSE(r.value()[0].isBrokenSymlink);
    EXPECT_EQ(r.value()[0].type, FileType::Directory);
    EXPECT_FALSE(r.value()[1].isSymlink);
}

TEST(FileExplorerTest, SymlinkToFileReportsTargetSize) {
    TempDir tmp;
    tmp.writeFile("data.bin", "12345678");
    fs::create_symlink(tmp / "data.bin", tmp / "alias");

    auto r = FileExplorer().list(tmp.path(), {});
    ASSERT_TRUE(r.ok());
    EXPECT_EQ(r.value()[0].name, "alias");
    EXPECT_TRUE(r.value()[0].isSymlink);
    EXPECT_EQ(r.value()[0].type, FileType::Regular);
    EXPECT_EQ(r.value()[0].size, 8u);
}

TEST(FileExplorerTest, BrokenSymlinkIsListedAndFlagged) {
    TempDir tmp;
    fs::create_symlink(tmp / "does-not-exist", tmp / "dangling");

    auto r = FileExplorer().list(tmp.path(), {});
    ASSERT_TRUE(r.ok());
    ASSERT_EQ(r.value().size(), 1u);
    EXPECT_TRUE(r.value()[0].isSymlink);
    EXPECT_TRUE(r.value()[0].isBrokenSymlink);
    EXPECT_EQ(r.value()[0].type, FileType::Other);
}

TEST(FileExplorerTest, SelfReferencingSymlinksDoNotLoop) {
    TempDir tmp;
    fs::create_directory_symlink(tmp.path(), tmp / "parent-loop");
    fs::create_symlink(tmp / "self", tmp / "self");

    auto r = FileExplorer().list(tmp.path(), {});
    ASSERT_TRUE(r.ok());
    ASSERT_EQ(names(r.value()), (Names{"parent-loop", "self"}));
    EXPECT_EQ(r.value()[0].type, FileType::Directory);
    EXPECT_TRUE(r.value()[1].isBrokenSymlink) << "a link to itself cannot be resolved";
}

TEST(FileExplorerTest, ListsThroughASymlinkedDirectory) {
    TempDir tmp;
    tmp.writeFile("target/inside.txt");
    fs::create_directory_symlink(tmp / "target", tmp / "link");

    auto r = FileExplorer().list(tmp / "link", {});
    ASSERT_TRUE(r.ok());
    ASSERT_EQ(r.value().size(), 1u);
    EXPECT_EQ(r.value()[0].path, tmp / "link" / "inside.txt");
}

TEST(FileExplorerTest, HandlesAwkwardFileNames) {
    TempDir tmp;
    tmp.writeFile("with space.txt");
    tmp.writeFile("new\nline");
    tmp.writeFile("\xff\xfe-not-utf8");
    tmp.writeFile("été.md");

    auto r = FileExplorer().list(tmp.path(), {});
    ASSERT_TRUE(r.ok());
    EXPECT_EQ(r.value().size(), 4u);
}

TEST(FileExplorerTest, HomeDirectoryFollowsEnvironment) {
    const char* old = std::getenv("HOME");
    const std::string saved = old ? old : "";
    ::setenv("HOME", "/custom/home", 1);
    EXPECT_EQ(FileExplorer::homeDirectory(), "/custom/home");
    ::unsetenv("HOME");
    EXPECT_FALSE(FileExplorer::homeDirectory().empty());
    EXPECT_TRUE(FileExplorer::homeDirectory().is_absolute());
    if (old) ::setenv("HOME", saved.c_str(), 1);
}

TEST(FileEntryTest, MakeEntryOnMissingPathDoesNotThrow) {
    const auto e = fm::makeEntry("/definitely/not/here.txt");
    EXPECT_EQ(e.name, "here.txt");
    EXPECT_EQ(e.type, FileType::Other);
    EXPECT_EQ(e.size, 0u);
}

TEST(FileEntryTest, DirectoriesHaveNoExtension) {
    TempDir tmp;
    const auto e = fm::makeEntry(tmp.mkdir("archive.d"));
    EXPECT_TRUE(e.isDirectory());
    EXPECT_TRUE(e.extension.empty());
}

TEST(FileEntryTest, DotFilesHaveNoExtension) {
    TempDir tmp;
    const auto e = fm::makeEntry(tmp.writeFile(".bashrc"));
    EXPECT_TRUE(e.extension.empty());
    EXPECT_TRUE(e.isHidden);
}
