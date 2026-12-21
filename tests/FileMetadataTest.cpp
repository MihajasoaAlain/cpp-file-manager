#include "core/FileMetadata.hpp"

#include "TempDir.hpp"

#include <gtest/gtest.h>

#include <atomic>
#include <chrono>
#include <string>

#include <pwd.h>
#include <unistd.h>

namespace fs = std::filesystem;
using fm::ErrorCode;
using fm::FileMetadata;
using fm::FileType;
using fm::test::TempDir;

TEST(FileMetadataTest, FormatsPermissionsLikeLs) {
    EXPECT_EQ(FileMetadata::permissionsToString(0100644), "-rw-r--r--");
    EXPECT_EQ(FileMetadata::permissionsToString(0040755), "drwxr-xr-x");
    EXPECT_EQ(FileMetadata::permissionsToString(0120777), "lrwxrwxrwx");
    EXPECT_EQ(FileMetadata::permissionsToString(0100000), "----------");
    EXPECT_EQ(FileMetadata::permissionsToString(0010600), "prw-------");
    EXPECT_EQ(FileMetadata::permissionsToString(0140755), "srwxr-xr-x");
    EXPECT_EQ(FileMetadata::permissionsToString(0020620), "crw--w----");
    EXPECT_EQ(FileMetadata::permissionsToString(0060660), "brw-rw----");
}

TEST(FileMetadataTest, FormatsSpecialPermissionBits) {
    EXPECT_EQ(FileMetadata::permissionsToString(0104755), "-rwsr-xr-x");
    EXPECT_EQ(FileMetadata::permissionsToString(0104655), "-rwSr-xr-x");
    EXPECT_EQ(FileMetadata::permissionsToString(0102755), "-rwxr-sr-x");
    EXPECT_EQ(FileMetadata::permissionsToString(0102745), "-rwxr-Sr-x");
    EXPECT_EQ(FileMetadata::permissionsToString(0041777), "drwxrwxrwt");
    EXPECT_EQ(FileMetadata::permissionsToString(0041776), "drwxrwxrwT");
}

TEST(FileMetadataTest, FormatsSizesInBinaryUnits) {
    EXPECT_EQ(FileMetadata::formatSize(0), "0 B");
    EXPECT_EQ(FileMetadata::formatSize(1), "1 B");
    EXPECT_EQ(FileMetadata::formatSize(1023), "1023 B");
    EXPECT_EQ(FileMetadata::formatSize(1024), "1.0 KiB");
    EXPECT_EQ(FileMetadata::formatSize(1536), "1.5 KiB");
    EXPECT_EQ(FileMetadata::formatSize(1048576), "1.0 MiB");
    EXPECT_EQ(FileMetadata::formatSize(5ull * 1024 * 1024 * 1024), "5.0 GiB");
    EXPECT_EQ(FileMetadata::formatSize(3ull * 1024 * 1024 * 1024 * 1024), "3.0 TiB");
    EXPECT_EQ(FileMetadata::formatSize(UINTMAX_MAX), "16.0 EiB");
}

TEST(FileMetadataTest, ReadsRegularFile) {
    TempDir tmp;
    const auto file = tmp.writeFile("report.TXT", "12345");
    fs::permissions(file, fs::perms::owner_read | fs::perms::owner_write | fs::perms::group_read);

    auto r = FileMetadata::read(file);
    ASSERT_TRUE(r.ok());
    const auto& p = r.value();
    EXPECT_EQ(p.name, "report.TXT");
    EXPECT_EQ(p.path, file);
    EXPECT_EQ(p.type, FileType::Regular);
    EXPECT_EQ(p.typeDescription, "TXT file");
    EXPECT_EQ(p.size, 5u);
    EXPECT_EQ(p.mode, 0640u);
    EXPECT_EQ(p.permissions, "-rw-r-----");
    EXPECT_FALSE(p.isSymlink);
    EXPECT_TRUE(p.symlinkTarget.empty());

    const struct passwd* pw = ::getpwuid(::geteuid());
    ASSERT_NE(pw, nullptr);
    EXPECT_EQ(p.owner, pw->pw_name);
    EXPECT_FALSE(p.group.empty());

    const auto now = std::chrono::system_clock::now();
    EXPECT_LT(now - p.modified, std::chrono::minutes(5));
    EXPECT_LT(now - p.accessed, std::chrono::minutes(5));
    EXPECT_LT(now - p.statusChanged, std::chrono::minutes(5));
    if (p.created) {
        EXPECT_LT(now - *p.created, std::chrono::minutes(5));
    }
}

TEST(FileMetadataTest, DescribesTypes) {
    TempDir tmp;
    EXPECT_EQ(FileMetadata::read(tmp.mkdir("d")).value().typeDescription, "Folder");
    EXPECT_EQ(FileMetadata::read(tmp.writeFile("Makefile")).value().typeDescription, "File");
    EXPECT_EQ(FileMetadata::read(tmp.writeFile(".bashrc")).value().typeDescription, "File");
    EXPECT_EQ(FileMetadata::read(tmp.writeFile("a.tar.gz")).value().typeDescription, "GZ file");
}

TEST(FileMetadataTest, ReadsDirectory) {
    TempDir tmp;
    const auto dir = tmp.mkdir("folder");
    fs::permissions(dir, fs::perms::owner_all);

    auto r = FileMetadata::read(dir);
    ASSERT_TRUE(r.ok());
    EXPECT_EQ(r.value().type, FileType::Directory);
    EXPECT_EQ(r.value().permissions, "drwx------");
    EXPECT_EQ(r.value().mode, 0700u);
}

TEST(FileMetadataTest, ReadsSymlinkWithoutFollowing) {
    TempDir tmp;
    tmp.mkdir("real");
    fs::create_directory_symlink("real", tmp / "link");

    auto r = FileMetadata::read(tmp / "link");
    ASSERT_TRUE(r.ok());
    EXPECT_TRUE(r.value().isSymlink);
    EXPECT_EQ(r.value().symlinkTarget, "real");
    EXPECT_EQ(r.value().typeDescription, "Symbolic link");
    EXPECT_EQ(r.value().type, FileType::Directory);
    EXPECT_EQ(r.value().permissions.front(), 'l');
}

TEST(FileMetadataTest, ReadsBrokenSymlink) {
    TempDir tmp;
    fs::create_symlink("missing-target", tmp / "dangling");

    auto r = FileMetadata::read(tmp / "dangling");
    ASSERT_TRUE(r.ok());
    EXPECT_TRUE(r.value().isSymlink);
    EXPECT_EQ(r.value().symlinkTarget, "missing-target");
    EXPECT_EQ(r.value().type, FileType::Other);
}

TEST(FileMetadataTest, MissingPathIsNotFound) {
    TempDir tmp;
    auto r = FileMetadata::read(tmp / "ghost");
    ASSERT_FALSE(r.ok());
    EXPECT_EQ(r.error().code, ErrorCode::NotFound);
}

TEST(FileMetadataTest, RelativePathBecomesAbsolute) {
    auto r = FileMetadata::read(".");
    ASSERT_TRUE(r.ok());
    EXPECT_TRUE(r.value().path.is_absolute());
}

TEST(FileMetadataTest, RootHasAName) {
    auto r = FileMetadata::read("/");
    ASSERT_TRUE(r.ok());
    EXPECT_EQ(r.value().name, "/");
    EXPECT_EQ(r.value().owner, "root");
}

TEST(FileMetadataTest, DirectorySizeSumsNestedFiles) {
    TempDir tmp;
    tmp.writeFile("tree/a", std::string(10, 'x'));
    tmp.writeFile("tree/sub/b", std::string(200, 'x'));
    tmp.writeFile("tree/sub/deep/c", std::string(3000, 'x'));
    tmp.mkdir("tree/empty");

    auto r = FileMetadata::directorySize(tmp / "tree");
    ASSERT_TRUE(r.ok());
    EXPECT_EQ(r.value(), 3210u);
}

TEST(FileMetadataTest, DirectorySizeDoesNotFollowSymlinks) {
    TempDir tmp;
    tmp.writeFile("outside/huge", std::string(5000, 'x'));
    tmp.writeFile("tree/a", std::string(10, 'x'));
    fs::create_directory_symlink("../outside", tmp / "tree" / "link"); // 10 characters
    fs::create_directory_symlink(tmp / "tree", tmp / "tree" / "loop");

    auto r = FileMetadata::directorySize(tmp / "tree");
    ASSERT_TRUE(r.ok());
    const auto loopLength = (tmp / "tree").string().size();
    EXPECT_EQ(r.value(), 10u + 10u + loopLength);
}

TEST(FileMetadataTest, DirectorySizeSkipsUnreadableSubdirectories) {
    if (TempDir::runningAsRoot()) GTEST_SKIP() << "root ignores permissions";
    TempDir tmp;
    tmp.writeFile("tree/ok", std::string(7, 'x'));
    tmp.writeFile("tree/locked/hidden", std::string(100, 'x'));
    fs::permissions(tmp / "tree" / "locked", fs::perms::none);

    auto r = FileMetadata::directorySize(tmp / "tree");
    ASSERT_TRUE(r.ok());
    EXPECT_EQ(r.value(), 7u);
}

TEST(FileMetadataTest, DirectorySizeCanBeCancelled) {
    TempDir tmp;
    tmp.writeFile("tree/a", "x");
    std::atomic<bool> cancel{true};

    auto r = FileMetadata::directorySize(tmp / "tree", &cancel);
    ASSERT_FALSE(r.ok());
    EXPECT_EQ(r.error().code, ErrorCode::Cancelled);
}

TEST(FileMetadataTest, DirectorySizeOfMissingDirectoryFails) {
    TempDir tmp;
    auto r = FileMetadata::directorySize(tmp / "ghost");
    ASSERT_FALSE(r.ok());
    EXPECT_EQ(r.error().code, ErrorCode::NotFound);
}
