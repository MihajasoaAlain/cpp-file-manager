#include "operations/FileOperations.hpp"

#include "core/FileExplorer.hpp"
#include "TempDir.hpp"

#include <gtest/gtest.h>

#include <atomic>
#include <string>
#include <vector>

#include <sys/stat.h>

namespace fs = std::filesystem;
using fm::ConflictPolicy;
using fm::ErrorCode;
using fm::FileOperations;
using fm::OperationContext;
using fm::test::TempDir;

namespace {

[[maybe_unused]] bool present(const fs::path& p) {
    std::error_code ec;
    return fs::exists(fs::symlink_status(p, ec));
}

[[maybe_unused]] unsigned modeOf(const fs::path& p) {
    struct stat st {};
    return ::lstat(p.c_str(), &st) == 0 ? (st.st_mode & 07777u) : 0u;
}

[[maybe_unused]] OperationContext withPolicy(ConflictPolicy policy) {
    OperationContext ctx;
    ctx.conflict = policy;
    return ctx;
}

} // namespace

// --- names -----------------------------------------------------------------

TEST(FileOperationsTest, RejectsInvalidNames) {
    EXPECT_FALSE(FileOperations::isValidName(""));
    EXPECT_FALSE(FileOperations::isValidName("."));
    EXPECT_FALSE(FileOperations::isValidName(".."));
    EXPECT_FALSE(FileOperations::isValidName("a/b"));
    EXPECT_FALSE(FileOperations::isValidName("/"));
    EXPECT_FALSE(FileOperations::isValidName(std::string_view("a\0b", 3)));
    EXPECT_FALSE(FileOperations::isValidName(std::string(256, 'x')));
}

TEST(FileOperationsTest, AcceptsValidNames) {
    EXPECT_TRUE(FileOperations::isValidName("a b.txt"));
    EXPECT_TRUE(FileOperations::isValidName(".hidden"));
    EXPECT_TRUE(FileOperations::isValidName("..."));
    EXPECT_TRUE(FileOperations::isValidName("été"));
    EXPECT_TRUE(FileOperations::isValidName(std::string(255, 'x')));
}

TEST(FileOperationsTest, ProtectsSystemLocations) {
    const auto home = fm::FileExplorer::homeDirectory();
    EXPECT_TRUE(FileOperations::isProtectedPath("/"));
    EXPECT_TRUE(FileOperations::isProtectedPath("/usr"));
    EXPECT_TRUE(FileOperations::isProtectedPath("/usr/"));
    EXPECT_TRUE(FileOperations::isProtectedPath("/usr/../etc"));
    EXPECT_TRUE(FileOperations::isProtectedPath(home));
    EXPECT_TRUE(FileOperations::isProtectedPath(home / "."));
    EXPECT_TRUE(FileOperations::isProtectedPath(""));
    EXPECT_FALSE(FileOperations::isProtectedPath(home / "x"));
    EXPECT_FALSE(FileOperations::isProtectedPath("/usr/share"));
}

TEST(FileOperationsTest, UniquePathNumbersExistingNames) {
    TempDir tmp;
    EXPECT_EQ(FileOperations::uniquePath(tmp / "a.txt"), tmp / "a.txt");
    tmp.writeFile("a.txt");
    EXPECT_EQ(FileOperations::uniquePath(tmp / "a.txt"), tmp / "a (1).txt");
    tmp.writeFile("a (1).txt");
    EXPECT_EQ(FileOperations::uniquePath(tmp / "a.txt"), tmp / "a (2).txt");

    tmp.mkdir("folder");
    EXPECT_EQ(FileOperations::uniquePath(tmp / "folder"), tmp / "folder (1)");
    tmp.writeFile(".profile");
    EXPECT_EQ(FileOperations::uniquePath(tmp / ".profile"), tmp / ".profile (1)");
}

TEST(FileOperationsTest, UniquePathTreatsBrokenSymlinkAsTaken) {
    TempDir tmp;
    fs::create_symlink("nowhere", tmp / "link");
    EXPECT_EQ(FileOperations::uniquePath(tmp / "link"), tmp / "link (1)");
}

// --- create ----------------------------------------------------------------

TEST(FileOperationsTest, CreatesEmptyFile) {
    TempDir tmp;
    FileOperations ops;
    auto r = ops.createFile(tmp.path(), "new.txt");
    ASSERT_TRUE(r.ok());
    EXPECT_EQ(r.value(), tmp / "new.txt");
    EXPECT_TRUE(fs::is_regular_file(tmp / "new.txt"));
    EXPECT_EQ(fs::file_size(tmp / "new.txt"), 0u);
}

TEST(FileOperationsTest, CreatesDirectory) {
    TempDir tmp;
    FileOperations ops;
    auto r = ops.createDirectory(tmp.path(), "sub dir");
    ASSERT_TRUE(r.ok());
    EXPECT_EQ(r.value(), tmp / "sub dir");
    EXPECT_TRUE(fs::is_directory(tmp / "sub dir"));
}

TEST(FileOperationsTest, CreateFileNeverTruncatesExisting) {
    TempDir tmp;
    tmp.writeFile("keep.txt", "precious");
    FileOperations ops;

    auto r = ops.createFile(tmp.path(), "keep.txt");
    ASSERT_FALSE(r.ok());
    EXPECT_EQ(r.error().code, ErrorCode::AlreadyExists);
    EXPECT_EQ(TempDir::readFile(tmp / "keep.txt"), "precious");
}

TEST(FileOperationsTest, CreateDirectoryOverExistingFails) {
    TempDir tmp;
    tmp.mkdir("taken");
    tmp.writeFile("file");
    FileOperations ops;
    EXPECT_EQ(ops.createDirectory(tmp.path(), "taken").error().code, ErrorCode::AlreadyExists);
    EXPECT_EQ(ops.createDirectory(tmp.path(), "file").error().code, ErrorCode::AlreadyExists);
    EXPECT_EQ(ops.createFile(tmp.path(), "taken").error().code, ErrorCode::AlreadyExists);
}

TEST(FileOperationsTest, CreateRejectsInvalidNames) {
    TempDir tmp;
    FileOperations ops;
    EXPECT_EQ(ops.createFile(tmp.path(), "").error().code, ErrorCode::InvalidArgument);
    EXPECT_EQ(ops.createFile(tmp.path(), "a/b").error().code, ErrorCode::InvalidArgument);
    EXPECT_EQ(ops.createDirectory(tmp.path(), "..").error().code, ErrorCode::InvalidArgument);
    EXPECT_TRUE(fs::is_empty(tmp.path()));
}

TEST(FileOperationsTest, CreateInMissingDirectoryIsNotFound) {
    TempDir tmp;
    FileOperations ops;
    EXPECT_EQ(ops.createFile(tmp / "ghost", "f").error().code, ErrorCode::NotFound);
    EXPECT_EQ(ops.createDirectory(tmp / "ghost", "d").error().code, ErrorCode::NotFound);
}

TEST(FileOperationsTest, CreateInReadOnlyDirectoryIsPermissionDenied) {
    if (TempDir::runningAsRoot()) GTEST_SKIP() << "root ignores permissions";
    TempDir tmp;
    const auto ro = tmp.mkdir("ro");
    fs::permissions(ro, fs::perms::owner_read | fs::perms::owner_exec);
    FileOperations ops;
    EXPECT_EQ(ops.createFile(ro, "f").error().code, ErrorCode::PermissionDenied);
    EXPECT_EQ(ops.createDirectory(ro, "d").error().code, ErrorCode::PermissionDenied);
}

// --- rename ----------------------------------------------------------------

TEST(FileOperationsTest, RenamesFileAndDirectory) {
    TempDir tmp;
    tmp.writeFile("old.txt", "data");
    tmp.writeFile("dir/inner");
    FileOperations ops;

    auto f = ops.rename(tmp / "old.txt", "new.txt");
    ASSERT_TRUE(f.ok());
    EXPECT_EQ(f.value(), tmp / "new.txt");
    EXPECT_FALSE(present(tmp / "old.txt"));
    EXPECT_EQ(TempDir::readFile(tmp / "new.txt"), "data");

    auto d = ops.rename(tmp / "dir", "renamed");
    ASSERT_TRUE(d.ok());
    EXPECT_TRUE(present(tmp / "renamed" / "inner"));
}

TEST(FileOperationsTest, RenameNeverReplacesExisting) {
    TempDir tmp;
    tmp.writeFile("a", "A");
    tmp.writeFile("b", "B");
    FileOperations ops;

    auto r = ops.rename(tmp / "a", "b");
    ASSERT_FALSE(r.ok());
    EXPECT_EQ(r.error().code, ErrorCode::AlreadyExists);
    EXPECT_EQ(TempDir::readFile(tmp / "a"), "A");
    EXPECT_EQ(TempDir::readFile(tmp / "b"), "B");
}

TEST(FileOperationsTest, RenameToSameNameIsANoOp) {
    TempDir tmp;
    tmp.writeFile("same", "x");
    FileOperations ops;
    auto r = ops.rename(tmp / "same", "same");
    ASSERT_TRUE(r.ok());
    EXPECT_EQ(TempDir::readFile(tmp / "same"), "x");
}

TEST(FileOperationsTest, RenameMissingSourceIsNotFound) {
    TempDir tmp;
    FileOperations ops;
    EXPECT_EQ(ops.rename(tmp / "ghost", "x").error().code, ErrorCode::NotFound);
}

TEST(FileOperationsTest, RenameRejectsInvalidNames) {
    TempDir tmp;
    tmp.writeFile("a");
    FileOperations ops;
    EXPECT_EQ(ops.rename(tmp / "a", "x/y").error().code, ErrorCode::InvalidArgument);
    EXPECT_EQ(ops.rename(tmp / "a", "").error().code, ErrorCode::InvalidArgument);
    EXPECT_TRUE(present(tmp / "a"));
}

TEST(FileOperationsTest, RenamesSymlinkNotItsTarget) {
    TempDir tmp;
    tmp.writeFile("target", "t");
    fs::create_symlink("target", tmp / "link");
    FileOperations ops;

    ASSERT_TRUE(ops.rename(tmp / "link", "alias").ok());
    EXPECT_TRUE(fs::is_symlink(tmp / "alias"));
    EXPECT_TRUE(present(tmp / "target"));
}
