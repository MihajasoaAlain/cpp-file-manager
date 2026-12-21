#include "operations/FileOperations.hpp"

#include "core/FileExplorer.hpp"
#include "TempDir.hpp"

#include <gtest/gtest.h>

#include <atomic>
#include <string>
#include <vector>

#include <sys/stat.h>
#include <unistd.h>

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

// --- copy ------------------------------------------------------------------

namespace {

std::size_t countEntries(const fs::path& dir) {
    std::size_t n = 0;
    for (auto it = fs::directory_iterator(dir); it != fs::directory_iterator(); ++it) ++n;
    return n;
}

const std::string kThreeMiB(3 * 1024 * 1024, 'z');

} // namespace

TEST(FileOperationsCopyTest, CopiesFileWithContentAndMode) {
    TempDir tmp;
    const auto src = tmp.writeFile("src/script.sh", "#!/bin/sh\necho hi\n");
    fs::permissions(src, fs::perms::owner_all | fs::perms::group_read);
    tmp.mkdir("dst");
    FileOperations ops;

    const auto report = ops.copy({src}, tmp / "dst", {});
    EXPECT_TRUE(report.ok());
    EXPECT_EQ(report.succeeded, 1u);
    EXPECT_EQ(TempDir::readFile(tmp / "dst" / "script.sh"), "#!/bin/sh\necho hi\n");
    EXPECT_EQ(modeOf(tmp / "dst" / "script.sh"), 0740u);
    EXPECT_TRUE(present(src)) << "copy must leave the source in place";
    EXPECT_EQ(countEntries(tmp / "dst"), 1u) << "no temporary files may be left behind";
}

TEST(FileOperationsCopyTest, CopiesEmptyFile) {
    TempDir tmp;
    tmp.writeFile("empty");
    tmp.mkdir("dst");
    EXPECT_TRUE(FileOperations().copy({tmp / "empty"}, tmp / "dst", {}).ok());
    EXPECT_EQ(fs::file_size(tmp / "dst" / "empty"), 0u);
}

TEST(FileOperationsCopyTest, CopiesNestedTree) {
    TempDir tmp;
    tmp.writeFile("tree/a.txt", "A");
    tmp.writeFile("tree/sub/b.txt", "B");
    tmp.writeFile("tree/sub/deep/c.txt", "C");
    tmp.mkdir("tree/empty");
    tmp.mkdir("dst");

    const auto report = FileOperations().copy({tmp / "tree"}, tmp / "dst", {});
    EXPECT_TRUE(report.ok());
    EXPECT_EQ(report.succeeded, 1u);
    EXPECT_EQ(TempDir::readFile(tmp / "dst/tree/a.txt"), "A");
    EXPECT_EQ(TempDir::readFile(tmp / "dst/tree/sub/b.txt"), "B");
    EXPECT_EQ(TempDir::readFile(tmp / "dst/tree/sub/deep/c.txt"), "C");
    EXPECT_TRUE(fs::is_directory(tmp / "dst/tree/empty"));
}

TEST(FileOperationsCopyTest, PreservesDirectoryMode) {
    TempDir tmp;
    tmp.writeFile("private/x");
    fs::permissions(tmp / "private", fs::perms::owner_all);
    tmp.mkdir("dst");
    EXPECT_TRUE(FileOperations().copy({tmp / "private"}, tmp / "dst", {}).ok());
    EXPECT_EQ(modeOf(tmp / "dst/private"), 0700u);
}

TEST(FileOperationsCopyTest, CopiesSeveralSources) {
    TempDir tmp;
    tmp.writeFile("a", "1");
    tmp.writeFile("b", "2");
    tmp.writeFile("d/c", "3");
    tmp.mkdir("dst");

    const auto report = FileOperations().copy({tmp / "a", tmp / "b", tmp / "d"}, tmp / "dst", {});
    EXPECT_TRUE(report.ok());
    EXPECT_EQ(report.succeeded, 3u);
    EXPECT_EQ(countEntries(tmp / "dst"), 3u);
}

TEST(FileOperationsCopyTest, CopiesSymlinkAsSymlink) {
    TempDir tmp;
    tmp.writeFile("real/data", "payload");
    fs::create_directory_symlink("real", tmp / "link");
    fs::create_symlink("gone", tmp / "dangling");
    tmp.mkdir("dst");

    const auto report = FileOperations().copy({tmp / "link", tmp / "dangling"}, tmp / "dst", {});
    EXPECT_TRUE(report.ok());
    EXPECT_TRUE(fs::is_symlink(tmp / "dst/link"));
    EXPECT_EQ(fs::read_symlink(tmp / "dst/link"), "real");
    EXPECT_EQ(fs::read_symlink(tmp / "dst/dangling"), "gone");
}

TEST(FileOperationsCopyTest, DoesNotFollowSymlinksInsideTrees) {
    TempDir tmp;
    tmp.writeFile("outside/secret", "s");
    tmp.writeFile("tree/file", "f");
    fs::create_directory_symlink(tmp / "outside", tmp / "tree/out");
    fs::create_directory_symlink(tmp / "tree", tmp / "tree/loop");
    tmp.mkdir("dst");

    const auto report = FileOperations().copy({tmp / "tree"}, tmp / "dst", {});
    EXPECT_TRUE(report.ok());
    EXPECT_TRUE(fs::is_symlink(tmp / "dst/tree/out"));
    EXPECT_TRUE(fs::is_symlink(tmp / "dst/tree/loop"));
}

TEST(FileOperationsCopyTest, ConflictFailsByDefault) {
    TempDir tmp;
    tmp.writeFile("src/f", "new");
    tmp.writeFile("dst/f", "old");

    const auto report = FileOperations().copy({tmp / "src/f"}, tmp / "dst", {});
    EXPECT_FALSE(report.ok());
    EXPECT_EQ(report.succeeded, 0u);
    ASSERT_EQ(report.errors.size(), 1u);
    EXPECT_EQ(report.errors[0].code, ErrorCode::AlreadyExists);
    EXPECT_EQ(report.errors[0].path, tmp / "dst/f");
    EXPECT_EQ(TempDir::readFile(tmp / "dst/f"), "old");
}

TEST(FileOperationsCopyTest, ConflictSkip) {
    TempDir tmp;
    tmp.writeFile("src/f", "new");
    tmp.writeFile("src/g", "g");
    tmp.writeFile("dst/f", "old");

    const auto report = FileOperations().copy({tmp / "src/f", tmp / "src/g"}, tmp / "dst",
                                              withPolicy(ConflictPolicy::Skip));
    EXPECT_TRUE(report.ok());
    EXPECT_EQ(report.skipped, 1u);
    EXPECT_EQ(report.succeeded, 1u);
    EXPECT_EQ(TempDir::readFile(tmp / "dst/f"), "old");
}

TEST(FileOperationsCopyTest, ConflictOverwriteReplacesFile) {
    TempDir tmp;
    tmp.writeFile("src/f", "new");
    tmp.writeFile("dst/f", "old content that is longer");

    const auto report = FileOperations().copy({tmp / "src/f"}, tmp / "dst",
                                              withPolicy(ConflictPolicy::Overwrite));
    EXPECT_TRUE(report.ok());
    EXPECT_EQ(TempDir::readFile(tmp / "dst/f"), "new");
}

TEST(FileOperationsCopyTest, ConflictOverwriteMergesDirectories) {
    TempDir tmp;
    tmp.writeFile("src/d/shared", "new");
    tmp.writeFile("src/d/added", "added");
    tmp.writeFile("dst/d/shared", "old");
    tmp.writeFile("dst/d/kept", "kept");

    const auto report = FileOperations().copy({tmp / "src/d"}, tmp / "dst",
                                              withPolicy(ConflictPolicy::Overwrite));
    EXPECT_TRUE(report.ok());
    EXPECT_EQ(TempDir::readFile(tmp / "dst/d/shared"), "new");
    EXPECT_EQ(TempDir::readFile(tmp / "dst/d/added"), "added");
    EXPECT_EQ(TempDir::readFile(tmp / "dst/d/kept"), "kept");
}

TEST(FileOperationsCopyTest, OverwriteRefusesToReplaceDirectoryWithFile) {
    TempDir tmp;
    tmp.writeFile("src/name", "file");
    tmp.writeFile("dst/name/inside", "dir content");

    const auto report = FileOperations().copy({tmp / "src/name"}, tmp / "dst",
                                              withPolicy(ConflictPolicy::Overwrite));
    ASSERT_EQ(report.errors.size(), 1u);
    EXPECT_EQ(report.errors[0].code, ErrorCode::AlreadyExists);
    EXPECT_EQ(TempDir::readFile(tmp / "dst/name/inside"), "dir content");
}

TEST(FileOperationsCopyTest, ConflictKeepBothNumbersTheCopy) {
    TempDir tmp;
    tmp.writeFile("src/f.txt", "new");
    tmp.writeFile("dst/f.txt", "old");

    const auto report = FileOperations().copy({tmp / "src/f.txt"}, tmp / "dst",
                                              withPolicy(ConflictPolicy::KeepBoth));
    EXPECT_TRUE(report.ok());
    EXPECT_EQ(TempDir::readFile(tmp / "dst/f.txt"), "old");
    EXPECT_EQ(TempDir::readFile(tmp / "dst/f (1).txt"), "new");
}

TEST(FileOperationsCopyTest, DuplicatesInPlaceWithKeepBoth) {
    TempDir tmp;
    tmp.writeFile("f.txt", "data");
    tmp.writeFile("d/x", "x");

    const auto report = FileOperations().copy({tmp / "f.txt", tmp / "d"}, tmp.path(),
                                              withPolicy(ConflictPolicy::KeepBoth));
    EXPECT_TRUE(report.ok());
    EXPECT_EQ(TempDir::readFile(tmp / "f (1).txt"), "data");
    EXPECT_EQ(TempDir::readFile(tmp / "d (1)/x"), "x");
}

TEST(FileOperationsCopyTest, OverwritingAFileWithItselfIsRefused) {
    TempDir tmp;
    tmp.writeFile("f.txt", "data");

    const auto report = FileOperations().copy({tmp / "f.txt"}, tmp.path(),
                                              withPolicy(ConflictPolicy::Overwrite));
    ASSERT_EQ(report.errors.size(), 1u);
    EXPECT_EQ(report.errors[0].code, ErrorCode::InvalidArgument);
    EXPECT_EQ(TempDir::readFile(tmp / "f.txt"), "data");
}

TEST(FileOperationsCopyTest, RefusesToCopyDirectoryIntoItself) {
    TempDir tmp;
    tmp.writeFile("d/sub/deep/x", "x");
    FileOperations ops;

    for (const auto& dest : {tmp / "d", tmp / "d/sub", tmp / "d/sub/deep", tmp / "d/sub/../sub"}) {
        const auto report = ops.copy({tmp / "d"}, dest, withPolicy(ConflictPolicy::KeepBoth));
        ASSERT_EQ(report.errors.size(), 1u) << dest;
        EXPECT_EQ(report.errors[0].code, ErrorCode::InvalidArgument) << dest;
    }
    EXPECT_EQ(countEntries(tmp / "d"), 1u);
    EXPECT_EQ(countEntries(tmp / "d/sub"), 1u);
    EXPECT_EQ(countEntries(tmp / "d/sub/deep"), 1u);
}

TEST(FileOperationsCopyTest, RefusesToCopyDirectoryIntoItselfThroughSymlink) {
    TempDir tmp;
    tmp.writeFile("d/sub/x", "x");
    fs::create_directory_symlink(tmp / "d/sub", tmp / "shortcut");

    const auto report = FileOperations().copy({tmp / "d"}, tmp / "shortcut", {});
    ASSERT_EQ(report.errors.size(), 1u);
    EXPECT_EQ(report.errors[0].code, ErrorCode::InvalidArgument);
    EXPECT_EQ(countEntries(tmp / "d/sub"), 1u);
}

TEST(FileOperationsCopyTest, SiblingWithSharedPrefixIsNotInside) {
    TempDir tmp;
    tmp.writeFile("data/x", "x");
    tmp.mkdir("data-backup");
    EXPECT_TRUE(FileOperations().copy({tmp / "data"}, tmp / "data-backup", {}).ok());
    EXPECT_TRUE(present(tmp / "data-backup/data/x"));
}

TEST(FileOperationsCopyTest, ReportsProgressUpToTotal) {
    TempDir tmp;
    tmp.writeFile("src/big", kThreeMiB);
    tmp.writeFile("src/small", "abc");
    tmp.mkdir("dst");

    std::vector<fm::Progress> seen;
    OperationContext ctx;
    ctx.onProgress = [&](const fm::Progress& p) { seen.push_back(p); };

    const auto report = FileOperations().copy({tmp / "src"}, tmp / "dst", ctx);
    EXPECT_TRUE(report.ok());
    ASSERT_GE(seen.size(), 4u) << "a 3 MiB file must be reported chunk by chunk";
    EXPECT_EQ(seen.back().bytesTotal, kThreeMiB.size() + 3);
    EXPECT_EQ(seen.back().bytesDone, seen.back().bytesTotal);
    EXPECT_EQ(seen.back().itemsTotal, 3u); // directory + two files
    EXPECT_EQ(seen.back().itemsDone, 3u);
    for (std::size_t i = 1; i < seen.size(); ++i) {
        EXPECT_GE(seen[i].bytesDone, seen[i - 1].bytesDone);
        EXPECT_LE(seen[i].bytesDone, seen[i].bytesTotal);
    }
    EXPECT_EQ(TempDir::readFile(tmp / "dst/src/big"), kThreeMiB);
}

TEST(FileOperationsCopyTest, CancelMidFileLeavesNoPartialFile) {
    TempDir tmp;
    tmp.writeFile("src/big", kThreeMiB);
    tmp.writeFile("src/later", "never copied");
    tmp.mkdir("dst");

    std::atomic<bool> cancel{false};
    OperationContext ctx;
    ctx.cancel = &cancel;
    ctx.onProgress = [&](const fm::Progress& p) {
        if (p.bytesDone > 0) cancel = true;
    };

    const auto report = FileOperations().copy({tmp / "src/big", tmp / "src/later"}, tmp / "dst", ctx);
    EXPECT_TRUE(report.cancelled);
    EXPECT_FALSE(report.ok());
    EXPECT_EQ(report.succeeded, 0u);
    EXPECT_EQ(countEntries(tmp / "dst"), 0u) << "partial and temporary files must be removed";
}

TEST(FileOperationsCopyTest, CancelledBeforeStartCopiesNothing) {
    TempDir tmp;
    tmp.writeFile("f");
    tmp.mkdir("dst");
    std::atomic<bool> cancel{true};
    OperationContext ctx;
    ctx.cancel = &cancel;

    const auto report = FileOperations().copy({tmp / "f"}, tmp / "dst", ctx);
    EXPECT_TRUE(report.cancelled);
    EXPECT_EQ(countEntries(tmp / "dst"), 0u);
}

TEST(FileOperationsCopyTest, FailedOverwriteKeepsExistingDestination) {
    if (TempDir::runningAsRoot()) GTEST_SKIP() << "root ignores permissions";
    TempDir tmp;
    const auto src = tmp.writeFile("src/f", "new");
    fs::permissions(src, fs::perms::none);
    tmp.writeFile("dst/f", "old");

    const auto report = FileOperations().copy({src}, tmp / "dst",
                                              withPolicy(ConflictPolicy::Overwrite));
    ASSERT_EQ(report.errors.size(), 1u);
    EXPECT_EQ(report.errors[0].code, ErrorCode::PermissionDenied);
    EXPECT_EQ(TempDir::readFile(tmp / "dst/f"), "old");
    EXPECT_EQ(countEntries(tmp / "dst"), 1u);
}

TEST(FileOperationsCopyTest, UnreadableSubdirectoryIsReportedAndRestContinues) {
    if (TempDir::runningAsRoot()) GTEST_SKIP() << "root ignores permissions";
    TempDir tmp;
    tmp.writeFile("tree/a.txt", "A");
    tmp.writeFile("tree/locked/secret", "S");
    tmp.writeFile("tree/z.txt", "Z");
    fs::permissions(tmp / "tree/locked", fs::perms::none);
    tmp.mkdir("dst");

    const auto report = FileOperations().copy({tmp / "tree"}, tmp / "dst", {});
    ASSERT_EQ(report.errors.size(), 1u);
    EXPECT_EQ(report.errors[0].code, ErrorCode::PermissionDenied);
    EXPECT_EQ(report.errors[0].path, tmp / "tree/locked");
    EXPECT_EQ(report.succeeded, 0u) << "a partially copied source is not a success";
    EXPECT_EQ(TempDir::readFile(tmp / "dst/tree/a.txt"), "A");
    EXPECT_EQ(TempDir::readFile(tmp / "dst/tree/z.txt"), "Z");
}

TEST(FileOperationsCopyTest, MissingSourceIsReportedAndOthersProceed) {
    TempDir tmp;
    tmp.writeFile("real", "r");
    tmp.mkdir("dst");

    const auto report = FileOperations().copy({tmp / "ghost", tmp / "real"}, tmp / "dst", {});
    ASSERT_EQ(report.errors.size(), 1u);
    EXPECT_EQ(report.errors[0].code, ErrorCode::NotFound);
    EXPECT_EQ(report.errors[0].path, tmp / "ghost");
    EXPECT_EQ(report.succeeded, 1u);
    EXPECT_TRUE(present(tmp / "dst/real"));
}

TEST(FileOperationsCopyTest, DestinationMustBeAnExistingDirectory) {
    TempDir tmp;
    tmp.writeFile("f");
    tmp.writeFile("not-a-dir");
    FileOperations ops;

    auto toFile = ops.copy({tmp / "f"}, tmp / "not-a-dir", {});
    ASSERT_EQ(toFile.errors.size(), 1u);
    EXPECT_EQ(toFile.errors[0].code, ErrorCode::NotADirectory);

    auto toNowhere = ops.copy({tmp / "f"}, tmp / "ghost", {});
    ASSERT_EQ(toNowhere.errors.size(), 1u);
    EXPECT_EQ(toNowhere.errors[0].code, ErrorCode::NotFound);
}

TEST(FileOperationsCopyTest, ReadOnlyDestinationIsPermissionDenied) {
    if (TempDir::runningAsRoot()) GTEST_SKIP() << "root ignores permissions";
    TempDir tmp;
    tmp.writeFile("f", "x");
    const auto ro = tmp.mkdir("ro");
    fs::permissions(ro, fs::perms::owner_read | fs::perms::owner_exec);

    const auto report = FileOperations().copy({tmp / "f"}, ro, {});
    ASSERT_EQ(report.errors.size(), 1u);
    EXPECT_EQ(report.errors[0].code, ErrorCode::PermissionDenied);
}

TEST(FileOperationsCopyTest, EmptySourceListSucceeds) {
    TempDir tmp;
    const auto report = FileOperations().copy({}, tmp.path(), {});
    EXPECT_TRUE(report.ok());
    EXPECT_EQ(report.succeeded, 0u);
}

// --- move ------------------------------------------------------------------

TEST(FileOperationsMoveTest, MovesFile) {
    TempDir tmp;
    tmp.writeFile("src/f", "data");
    tmp.mkdir("dst");

    const auto report = FileOperations().move({tmp / "src/f"}, tmp / "dst", {});
    EXPECT_TRUE(report.ok());
    EXPECT_EQ(report.succeeded, 1u);
    EXPECT_FALSE(present(tmp / "src/f"));
    EXPECT_EQ(TempDir::readFile(tmp / "dst/f"), "data");
}

TEST(FileOperationsMoveTest, MovesTree) {
    TempDir tmp;
    tmp.writeFile("tree/sub/x", "x");
    tmp.mkdir("dst");

    EXPECT_TRUE(FileOperations().move({tmp / "tree"}, tmp / "dst", {}).ok());
    EXPECT_FALSE(present(tmp / "tree"));
    EXPECT_EQ(TempDir::readFile(tmp / "dst/tree/sub/x"), "x");
}

TEST(FileOperationsMoveTest, MovesSymlinkNotTarget) {
    TempDir tmp;
    tmp.writeFile("target", "t");
    fs::create_symlink(tmp / "target", tmp / "link");
    tmp.mkdir("dst");

    EXPECT_TRUE(FileOperations().move({tmp / "link"}, tmp / "dst", {}).ok());
    EXPECT_TRUE(fs::is_symlink(tmp / "dst/link"));
    EXPECT_TRUE(present(tmp / "target"));
}

TEST(FileOperationsMoveTest, ConflictFailsAndKeepsBoth) {
    TempDir tmp;
    tmp.writeFile("src/f", "new");
    tmp.writeFile("dst/f", "old");

    const auto report = FileOperations().move({tmp / "src/f"}, tmp / "dst", {});
    ASSERT_EQ(report.errors.size(), 1u);
    EXPECT_EQ(report.errors[0].code, ErrorCode::AlreadyExists);
    EXPECT_EQ(TempDir::readFile(tmp / "src/f"), "new");
    EXPECT_EQ(TempDir::readFile(tmp / "dst/f"), "old");
}

TEST(FileOperationsMoveTest, ConflictPolicies) {
    TempDir tmp;
    FileOperations ops;

    tmp.writeFile("s1/f", "new");
    tmp.writeFile("d1/f", "old");
    auto skip = ops.move({tmp / "s1/f"}, tmp / "d1", withPolicy(ConflictPolicy::Skip));
    EXPECT_EQ(skip.skipped, 1u);
    EXPECT_TRUE(present(tmp / "s1/f"));
    EXPECT_EQ(TempDir::readFile(tmp / "d1/f"), "old");

    tmp.writeFile("s2/f", "new");
    tmp.writeFile("d2/f", "old");
    EXPECT_TRUE(ops.move({tmp / "s2/f"}, tmp / "d2", withPolicy(ConflictPolicy::Overwrite)).ok());
    EXPECT_FALSE(present(tmp / "s2/f"));
    EXPECT_EQ(TempDir::readFile(tmp / "d2/f"), "new");

    tmp.writeFile("s3/f.txt", "new");
    tmp.writeFile("d3/f.txt", "old");
    EXPECT_TRUE(ops.move({tmp / "s3/f.txt"}, tmp / "d3", withPolicy(ConflictPolicy::KeepBoth)).ok());
    EXPECT_FALSE(present(tmp / "s3/f.txt"));
    EXPECT_EQ(TempDir::readFile(tmp / "d3/f.txt"), "old");
    EXPECT_EQ(TempDir::readFile(tmp / "d3/f (1).txt"), "new");
}

TEST(FileOperationsMoveTest, OverwriteMergesDirectories) {
    TempDir tmp;
    tmp.writeFile("src/d/shared", "new");
    tmp.writeFile("src/d/added", "added");
    tmp.writeFile("dst/d/shared", "old");
    tmp.writeFile("dst/d/kept", "kept");

    const auto report = FileOperations().move({tmp / "src/d"}, tmp / "dst",
                                              withPolicy(ConflictPolicy::Overwrite));
    EXPECT_TRUE(report.ok());
    EXPECT_FALSE(present(tmp / "src/d"));
    EXPECT_EQ(TempDir::readFile(tmp / "dst/d/shared"), "new");
    EXPECT_EQ(TempDir::readFile(tmp / "dst/d/added"), "added");
    EXPECT_EQ(TempDir::readFile(tmp / "dst/d/kept"), "kept");
}

TEST(FileOperationsMoveTest, RefusesToMoveDirectoryIntoItself) {
    TempDir tmp;
    tmp.writeFile("d/sub/x", "x");

    const auto report = FileOperations().move({tmp / "d"}, tmp / "d/sub", {});
    ASSERT_EQ(report.errors.size(), 1u);
    EXPECT_EQ(report.errors[0].code, ErrorCode::InvalidArgument);
    EXPECT_TRUE(present(tmp / "d/sub/x"));
    EXPECT_EQ(countEntries(tmp / "d/sub"), 1u);
}

TEST(FileOperationsMoveTest, MovingToWhereItAlreadyIsIsSkipped) {
    TempDir tmp;
    tmp.writeFile("f", "data");

    for (auto policy : {ConflictPolicy::Fail, ConflictPolicy::Overwrite, ConflictPolicy::KeepBoth}) {
        const auto report = FileOperations().move({tmp / "f"}, tmp.path(), withPolicy(policy));
        EXPECT_TRUE(report.ok());
        EXPECT_EQ(report.skipped, 1u);
    }
    EXPECT_EQ(TempDir::readFile(tmp / "f"), "data");
    EXPECT_EQ(countEntries(tmp.path()), 1u);
}

TEST(FileOperationsMoveTest, MissingSourceIsNotFound) {
    TempDir tmp;
    tmp.mkdir("dst");
    const auto report = FileOperations().move({tmp / "ghost"}, tmp / "dst", {});
    ASSERT_EQ(report.errors.size(), 1u);
    EXPECT_EQ(report.errors[0].code, ErrorCode::NotFound);
}

TEST(FileOperationsMoveTest, ReportsProgress) {
    TempDir tmp;
    tmp.writeFile("a", "12345");
    tmp.writeFile("b", "678");
    tmp.mkdir("dst");

    fm::Progress last;
    OperationContext ctx;
    ctx.onProgress = [&](const fm::Progress& p) { last = p; };
    EXPECT_TRUE(FileOperations().move({tmp / "a", tmp / "b"}, tmp / "dst", ctx).ok());
    EXPECT_EQ(last.itemsDone, 2u);
    EXPECT_EQ(last.itemsTotal, 2u);
    EXPECT_EQ(last.bytesDone, 8u);
    EXPECT_EQ(last.bytesTotal, 8u);
}

TEST(FileOperationsMoveTest, MovesAcrossFilesystems) {
    // /dev/shm is usually a separate tmpfs; skip when no second filesystem
    // is available to the test.
    const fs::path shm = "/dev/shm";
    struct stat a {}, b {};
    TempDir tmp;
    if (::stat(shm.c_str(), &a) != 0 || ::stat(tmp.path().c_str(), &b) != 0 ||
        a.st_dev == b.st_dev || ::access(shm.c_str(), W_OK) != 0) {
        GTEST_SKIP() << "no second writable filesystem";
    }
    std::string pattern = (shm / "fm-test-XXXXXX").string();
    ASSERT_NE(::mkdtemp(pattern.data()), nullptr);
    const fs::path other = pattern;

    tmp.writeFile("tree/sub/x", "payload");
    fs::create_symlink("sub", tmp / "tree/link");
    const auto report = FileOperations().move({tmp / "tree"}, other, {});
    EXPECT_TRUE(report.ok());
    EXPECT_FALSE(present(tmp / "tree"));
    EXPECT_EQ(TempDir::readFile(other / "tree/sub/x"), "payload");
    EXPECT_TRUE(fs::is_symlink(other / "tree/link"));

    fs::remove_all(other);
}
