#include "operations/Trash.hpp"

#include "TempDir.hpp"

#include <gtest/gtest.h>

#include <atomic>
#include <cstdlib>
#include <regex>
#include <string>

namespace fs = std::filesystem;
using fm::ErrorCode;
using fm::Trash;
using fm::test::TempDir;

namespace {

bool present(const fs::path& p) {
    std::error_code ec;
    return fs::exists(fs::symlink_status(p, ec));
}

/// Points HOME at a scratch directory for the lifetime of a test.
class ScopedHome {
public:
    explicit ScopedHome(const fs::path& home) {
        if (const char* old = std::getenv("HOME")) {
            saved_ = old;
            had_ = true;
        }
        ::setenv("HOME", home.c_str(), 1);
    }
    ~ScopedHome() {
        if (had_) {
            ::setenv("HOME", saved_.c_str(), 1);
        } else {
            ::unsetenv("HOME");
        }
    }

private:
    std::string saved_;
    bool had_ = false;
};

} // namespace

TEST(TrashTest, EncodesPaths) {
    EXPECT_EQ(Trash::encodePath("/home/u/plain-file_1.txt"), "/home/u/plain-file_1.txt");
    EXPECT_EQ(Trash::encodePath("/a b/c"), "/a%20b/c");
    EXPECT_EQ(Trash::encodePath("/100%"), "/100%25");
    EXPECT_EQ(Trash::encodePath("/été"), "/%C3%A9t%C3%A9");
    EXPECT_EQ(Trash::encodePath("/new\nline"), "/new%0Aline");
}

TEST(TrashTest, MovesFileAndWritesInfo) {
    TempDir tmp;
    Trash trash(tmp / "Trash");
    const auto file = tmp.writeFile("work/my report.txt", "content");

    auto r = trash.moveToTrash(file);
    ASSERT_TRUE(r.ok());
    EXPECT_EQ(r.value(), tmp / "Trash/files/my report.txt");
    EXPECT_FALSE(present(file));
    EXPECT_EQ(TempDir::readFile(r.value()), "content");

    const std::string info = TempDir::readFile(tmp / "Trash/info/my report.txt.trashinfo");
    const std::regex expected("\\[Trash Info\\]\nPath=" + Trash::encodePath(file) +
                              "\nDeletionDate=\\d{4}-\\d{2}-\\d{2}T\\d{2}:\\d{2}:\\d{2}\n");
    EXPECT_TRUE(std::regex_match(info, expected)) << info;
    EXPECT_NE(info.find("my%20report.txt"), std::string::npos);
}

TEST(TrashTest, SameNamesGetDistinctSlots) {
    TempDir tmp;
    Trash trash(tmp / "Trash");

    auto first = trash.moveToTrash(tmp.writeFile("a/note.txt", "one"));
    auto second = trash.moveToTrash(tmp.writeFile("b/note.txt", "two"));
    auto third = trash.moveToTrash(tmp.writeFile("c/note.txt", "three"));
    ASSERT_TRUE(first.ok() && second.ok() && third.ok());

    EXPECT_EQ(first.value().filename(), "note.txt");
    EXPECT_EQ(second.value().filename(), "note (1).txt");
    EXPECT_EQ(third.value().filename(), "note (2).txt");
    EXPECT_EQ(TempDir::readFile(second.value()), "two");
    EXPECT_TRUE(present(tmp / "Trash/info/note (1).txt.trashinfo"));
    EXPECT_NE(TempDir::readFile(tmp / "Trash/info/note (1).txt.trashinfo").find("/b/note.txt"),
              std::string::npos);
}

TEST(TrashTest, MovesDirectoryWithContents) {
    TempDir tmp;
    Trash trash(tmp / "Trash");
    tmp.writeFile("work/project/src/main.cpp", "int main() {}");

    auto r = trash.moveToTrash(tmp / "work/project");
    ASSERT_TRUE(r.ok());
    EXPECT_FALSE(present(tmp / "work/project"));
    EXPECT_EQ(TempDir::readFile(r.value() / "src/main.cpp"), "int main() {}");
}

TEST(TrashTest, TrashesSymlinkNotTarget) {
    TempDir tmp;
    Trash trash(tmp / "Trash");
    tmp.writeFile("work/target", "t");
    fs::create_symlink(tmp / "work/target", tmp / "work/link");

    auto r = trash.moveToTrash(tmp / "work/link");
    ASSERT_TRUE(r.ok());
    EXPECT_TRUE(fs::is_symlink(r.value()));
    EXPECT_TRUE(present(tmp / "work/target"));
}

TEST(TrashTest, MissingSourceIsNotFoundAndLeavesNoInfo) {
    TempDir tmp;
    Trash trash(tmp / "Trash");

    auto r = trash.moveToTrash(tmp / "work/ghost");
    ASSERT_FALSE(r.ok());
    EXPECT_EQ(r.error().code, ErrorCode::NotFound);
    EXPECT_FALSE(present(tmp / "Trash/info/ghost.trashinfo"));
}

TEST(TrashTest, RefusesProtectedLocations) {
    TempDir tmp;
    const auto home = tmp.mkdir("home");
    tmp.writeFile("home/keep", "k");
    ScopedHome scoped(home);
    Trash trash(tmp / "Trash");

    auto r = trash.moveToTrash(home);
    ASSERT_FALSE(r.ok());
    EXPECT_EQ(r.error().code, ErrorCode::Protected);
    EXPECT_TRUE(present(home / "keep"));

    EXPECT_EQ(trash.moveToTrash("/").error().code, ErrorCode::Protected);
}

TEST(TrashTest, RefusesToTrashTheTrashItself) {
    TempDir tmp;
    Trash trash(tmp / "Trash");
    ASSERT_TRUE(trash.moveToTrash(tmp.writeFile("work/f")).ok());

    EXPECT_EQ(trash.moveToTrash(tmp / "Trash").error().code, ErrorCode::InvalidArgument);
    EXPECT_EQ(trash.moveToTrash(tmp.path()).error().code, ErrorCode::InvalidArgument)
        << "a folder containing the trash cannot be moved into it";
    EXPECT_TRUE(present(tmp / "Trash/files/f"));
}

TEST(TrashTest, CanTrashOnSameFilesystem) {
    TempDir tmp;
    Trash trash(tmp / "Trash"); // not created yet: the nearest ancestor decides
    EXPECT_TRUE(trash.canTrash(tmp.writeFile("work/f")));
    EXPECT_FALSE(trash.canTrash("/proc/self/status"));
}

TEST(TrashTest, BatchReportsEachFailure) {
    TempDir tmp;
    Trash trash(tmp / "Trash");
    const auto a = tmp.writeFile("work/a");
    const auto b = tmp.writeFile("work/b");

    std::size_t lastDone = 0, lastTotal = 0;
    fm::OperationContext ctx;
    ctx.onProgress = [&](const fm::Progress& p) {
        lastDone = p.itemsDone;
        lastTotal = p.itemsTotal;
    };
    const auto report = trash.moveToTrash({a, tmp / "work/ghost", b}, ctx);
    EXPECT_EQ(report.succeeded, 2u);
    ASSERT_EQ(report.errors.size(), 1u);
    EXPECT_EQ(report.errors[0].code, ErrorCode::NotFound);
    EXPECT_EQ(lastTotal, 3u);
    EXPECT_EQ(lastDone, 3u);
    EXPECT_FALSE(present(a));
    EXPECT_FALSE(present(b));
}

TEST(TrashTest, BatchHonoursCancellation) {
    TempDir tmp;
    Trash trash(tmp / "Trash");
    const auto a = tmp.writeFile("work/a");
    const auto b = tmp.writeFile("work/b");

    std::atomic<bool> cancel{false};
    fm::OperationContext ctx;
    ctx.cancel = &cancel;
    ctx.onProgress = [&](const fm::Progress&) { cancel = true; };

    const auto report = trash.moveToTrash({a, b}, ctx);
    EXPECT_TRUE(report.cancelled);
    EXPECT_EQ(report.succeeded, 1u);
    EXPECT_TRUE(present(b));
}

TEST(TrashTest, DefaultRootFollowsXdgDataHome) {
    const char* old = std::getenv("XDG_DATA_HOME");
    const std::string saved = old ? old : "";
    ::setenv("XDG_DATA_HOME", "/custom/data", 1);
    EXPECT_EQ(Trash::defaultRoot(), "/custom/data/Trash");

    TempDir tmp;
    {
        ScopedHome scoped(tmp.path());
        ::unsetenv("XDG_DATA_HOME");
        EXPECT_EQ(Trash::defaultRoot(), tmp / ".local/share/Trash");
        ::setenv("XDG_DATA_HOME", "relative/ignored", 1);
        EXPECT_EQ(Trash::defaultRoot(), tmp / ".local/share/Trash");
    }
    if (old) {
        ::setenv("XDG_DATA_HOME", saved.c_str(), 1);
    } else {
        ::unsetenv("XDG_DATA_HOME");
    }
}

// --- permanent delete --------------------------------------------------------

using fm::FileOperations;

TEST(FileOperationsRemoveTest, RemovesFile) {
    TempDir tmp;
    const auto f = tmp.writeFile("work/f");
    const auto report = FileOperations().remove({f}, {});
    EXPECT_TRUE(report.ok());
    EXPECT_EQ(report.succeeded, 1u);
    EXPECT_FALSE(present(f));
}

TEST(FileOperationsRemoveTest, RemovesNestedTree) {
    TempDir tmp;
    tmp.writeFile("work/tree/a");
    tmp.writeFile("work/tree/sub/deep/b");
    tmp.mkdir("work/tree/empty");

    std::size_t done = 0, total = 0;
    fm::OperationContext ctx;
    ctx.onProgress = [&](const fm::Progress& p) {
        done = p.itemsDone;
        total = p.itemsTotal;
    };
    const auto report = FileOperations().remove({tmp / "work/tree"}, ctx);
    EXPECT_TRUE(report.ok());
    EXPECT_FALSE(present(tmp / "work/tree"));
    EXPECT_EQ(total, 6u);
    EXPECT_EQ(done, 6u);
}

TEST(FileOperationsRemoveTest, RemovesSymlinkAndKeepsTarget) {
    TempDir tmp;
    tmp.writeFile("work/target/precious", "p");
    fs::create_directory_symlink(tmp / "work/target", tmp / "work/link");

    EXPECT_TRUE(FileOperations().remove({tmp / "work/link"}, {}).ok());
    EXPECT_FALSE(present(tmp / "work/link"));
    EXPECT_EQ(TempDir::readFile(tmp / "work/target/precious"), "p");
}

TEST(FileOperationsRemoveTest, DoesNotFollowSymlinksInsideTree) {
    TempDir tmp;
    tmp.writeFile("outside/precious", "p");
    tmp.writeFile("work/tree/f");
    fs::create_directory_symlink(tmp / "outside", tmp / "work/tree/escape");

    EXPECT_TRUE(FileOperations().remove({tmp / "work/tree"}, {}).ok());
    EXPECT_EQ(TempDir::readFile(tmp / "outside/precious"), "p");
}

TEST(FileOperationsRemoveTest, MissingSourceIsNotFoundAndOthersProceed) {
    TempDir tmp;
    const auto f = tmp.writeFile("work/f");
    const auto report = FileOperations().remove({tmp / "work/ghost", f}, {});
    ASSERT_EQ(report.errors.size(), 1u);
    EXPECT_EQ(report.errors[0].code, ErrorCode::NotFound);
    EXPECT_EQ(report.succeeded, 1u);
    EXPECT_FALSE(present(f));
}

TEST(FileOperationsRemoveTest, RefusesProtectedLocations) {
    TempDir tmp;
    const auto home = tmp.mkdir("home");
    tmp.writeFile("home/keep", "k");
    ScopedHome scoped(home);

    const auto report = FileOperations().remove({home, "/"}, {});
    EXPECT_EQ(report.succeeded, 0u);
    ASSERT_EQ(report.errors.size(), 2u);
    EXPECT_EQ(report.errors[0].code, ErrorCode::Protected);
    EXPECT_EQ(report.errors[1].code, ErrorCode::Protected);
    EXPECT_TRUE(present(home / "keep"));
}

TEST(FileOperationsRemoveTest, CancellationStopsBeforeRemainingSources) {
    TempDir tmp;
    const auto a = tmp.writeFile("work/a");
    const auto b = tmp.writeFile("work/b");

    std::atomic<bool> cancel{false};
    fm::OperationContext ctx;
    ctx.cancel = &cancel;
    ctx.onProgress = [&](const fm::Progress&) { cancel = true; };

    const auto report = FileOperations().remove({a, b}, ctx);
    EXPECT_TRUE(report.cancelled);
    EXPECT_EQ(report.succeeded, 1u);
    EXPECT_FALSE(present(a));
    EXPECT_TRUE(present(b));
}

TEST(FileOperationsRemoveTest, UnwritableParentIsPermissionDenied) {
    if (TempDir::runningAsRoot()) GTEST_SKIP() << "root ignores permissions";
    TempDir tmp;
    const auto f = tmp.writeFile("work/ro/f");
    fs::permissions(tmp / "work/ro", fs::perms::owner_read | fs::perms::owner_exec);

    const auto report = FileOperations().remove({f}, {});
    ASSERT_EQ(report.errors.size(), 1u);
    EXPECT_EQ(report.errors[0].code, ErrorCode::PermissionDenied);
    EXPECT_TRUE(present(f));
}

TEST(FileOperationsRemoveTest, PartiallyRemovableTreeReportsWhatRemains) {
    if (TempDir::runningAsRoot()) GTEST_SKIP() << "root ignores permissions";
    TempDir tmp;
    tmp.writeFile("work/tree/free");
    tmp.writeFile("work/tree/ro/stuck");
    fs::permissions(tmp / "work/tree/ro", fs::perms::owner_read | fs::perms::owner_exec);

    const auto report = FileOperations().remove({tmp / "work/tree"}, {});
    EXPECT_EQ(report.succeeded, 0u);
    ASSERT_EQ(report.errors.size(), 1u);
    EXPECT_EQ(report.errors[0].path, tmp / "work/tree/ro/stuck");
    EXPECT_TRUE(present(tmp / "work/tree/ro/stuck"));
    EXPECT_FALSE(present(tmp / "work/tree/free"));
}
