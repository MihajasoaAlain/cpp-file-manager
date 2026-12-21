#include "search/FileSearch.hpp"

#include "core/FileExplorer.hpp"
#include "TempDir.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <atomic>
#include <string>
#include <vector>

namespace fs = std::filesystem;
using fm::ErrorCode;
using fm::FileSearch;
using fm::SearchQuery;
using fm::TypeFilter;
using fm::test::TempDir;

namespace {

using Names = std::vector<std::string>;

struct Outcome {
    Names names; ///< paths relative to the root, sorted
    fm::SearchStats stats;
};

Outcome run(const SearchQuery& q, const std::atomic<bool>* cancel = nullptr) {
    Outcome out;
    auto r = FileSearch().search(
        q, [&](const fm::FileEntry& e) { out.names.push_back(e.path.lexically_relative(q.root)); },
        cancel);
    EXPECT_TRUE(r.ok());
    if (r.ok()) out.stats = r.value();
    std::sort(out.names.begin(), out.names.end());
    return out;
}

SearchQuery query(const fs::path& root, std::string pattern = "") {
    SearchQuery q;
    q.root = root;
    q.namePattern = std::move(pattern);
    return q;
}

/// report.txt, notes.md, src/main.cpp, src/report_final.TXT, src/deep/Report.pdf
void makeTree(const TempDir& tmp) {
    tmp.writeFile("report.txt");
    tmp.writeFile("notes.md");
    tmp.writeFile("src/main.cpp");
    tmp.writeFile("src/report_final.TXT");
    tmp.writeFile("src/deep/Report.pdf");
}

} // namespace

TEST(FileSearchTest, MatchesNamesBySubstringOrGlob) {
    EXPECT_TRUE(FileSearch::matchesName("report.txt", "rep", false));
    EXPECT_TRUE(FileSearch::matchesName("report.txt", "REP", false));
    EXPECT_FALSE(FileSearch::matchesName("report.txt", "REP", true));
    EXPECT_TRUE(FileSearch::matchesName("report.txt", "ort.t", false));
    EXPECT_FALSE(FileSearch::matchesName("report.txt", "q", false));
    EXPECT_TRUE(FileSearch::matchesName("report.txt", "", false));

    EXPECT_TRUE(FileSearch::matchesName("report.txt", "*.txt", false));
    EXPECT_TRUE(FileSearch::matchesName("report.TXT", "*.txt", false));
    EXPECT_FALSE(FileSearch::matchesName("report.TXT", "*.txt", true));
    EXPECT_FALSE(FileSearch::matchesName("report.txt.bak", "*.txt", false));
    EXPECT_TRUE(FileSearch::matchesName("report.txt", "r?port*", false));
    EXPECT_FALSE(FileSearch::matchesName("rport.txt", "r?port*", false));
    EXPECT_TRUE(FileSearch::matchesName("anything", "*", false));
    EXPECT_TRUE(FileSearch::matchesName("", "*", false));
    EXPECT_FALSE(FileSearch::matchesName("", "?", false));
    EXPECT_TRUE(FileSearch::matchesName("abcabcabd", "*abd", false));
    EXPECT_TRUE(FileSearch::matchesName("a.b.c", "a*b*c", false));
    EXPECT_FALSE(FileSearch::matchesName("report", "rep?", false)) << "a glob spans the whole name";
}

TEST(FileSearchTest, GlobDoesNotBlowUpOnManyStars) {
    const std::string name(200, 'a');
    EXPECT_FALSE(FileSearch::matchesName(name, "*a*a*a*a*a*a*a*a*a*a*a*a*b", false));
}

TEST(FileSearchTest, ParsesExtensionLists) {
    EXPECT_EQ(FileSearch::parseExtensions(".CPP, hpp;txt"), (Names{"cpp", "hpp", "txt"}));
    EXPECT_EQ(FileSearch::parseExtensions("  md  "), (Names{"md"}));
    EXPECT_EQ(FileSearch::parseExtensions("*.jpg *.PNG"), (Names{"jpg", "png"}));
    EXPECT_EQ(FileSearch::parseExtensions("tar.gz"), (Names{"tar.gz"}));
    EXPECT_TRUE(FileSearch::parseExtensions("").empty());
    EXPECT_TRUE(FileSearch::parseExtensions(" , ; . ").empty());
    EXPECT_EQ(FileSearch::parseExtensions("cpp,cpp"), (Names{"cpp"}));
}

TEST(FileSearchTest, FindsNestedMatchesRecursively) {
    TempDir tmp;
    makeTree(tmp);
    const auto out = run(query(tmp.path(), "report"));
    EXPECT_EQ(out.names, (Names{"report.txt", "src/deep/Report.pdf", "src/report_final.TXT"}));
    EXPECT_EQ(out.stats.matched, 3u);
    EXPECT_EQ(out.stats.visited, 7u); // 5 files + 2 directories
    EXPECT_FALSE(out.stats.cancelled);
    EXPECT_FALSE(out.stats.truncated);
}

TEST(FileSearchTest, NonRecursiveStaysAtTopLevel) {
    TempDir tmp;
    makeTree(tmp);
    auto q = query(tmp.path(), "report");
    q.recursive = false;
    EXPECT_EQ(run(q).names, (Names{"report.txt"}));
}

TEST(FileSearchTest, CaseSensitiveSearch) {
    TempDir tmp;
    makeTree(tmp);
    auto q = query(tmp.path(), "Report");
    q.caseSensitive = true;
    EXPECT_EQ(run(q).names, (Names{"src/deep/Report.pdf"}));
}

TEST(FileSearchTest, FiltersByExtensionAlone) {
    TempDir tmp;
    makeTree(tmp);
    auto q = query(tmp.path());
    q.extensions = {"txt"};
    EXPECT_EQ(run(q).names, (Names{"report.txt", "src/report_final.TXT"}));

    q.extensions = {"cpp", "md"};
    EXPECT_EQ(run(q).names, (Names{"notes.md", "src/main.cpp"}));
}

TEST(FileSearchTest, CombinesNameAndExtension) {
    TempDir tmp;
    makeTree(tmp);
    auto q = query(tmp.path(), "report");
    q.extensions = {"pdf"};
    EXPECT_EQ(run(q).names, (Names{"src/deep/Report.pdf"}));
}

TEST(FileSearchTest, MatchesCompoundExtensions) {
    TempDir tmp;
    tmp.writeFile("backup.tar.gz");
    tmp.writeFile("plain.gz");
    auto q = query(tmp.path());
    q.extensions = {"tar.gz"};
    EXPECT_EQ(run(q).names, (Names{"backup.tar.gz"}));
}

TEST(FileSearchTest, ExtensionFilterNeverMatchesDirectories) {
    TempDir tmp;
    tmp.mkdir("folder.txt");
    tmp.writeFile("file.txt");
    auto q = query(tmp.path());
    q.extensions = {"txt"};
    EXPECT_EQ(run(q).names, (Names{"file.txt"}));
}

TEST(FileSearchTest, EmptyQueryListsEverything) {
    TempDir tmp;
    makeTree(tmp);
    EXPECT_EQ(run(query(tmp.path())).names.size(), 7u);
}

TEST(FileSearchTest, SkipsHiddenEntriesAndDirectoriesByDefault) {
    TempDir tmp;
    tmp.writeFile("visible.cfg");
    tmp.writeFile(".hidden.cfg");
    tmp.writeFile(".git/config.cfg");

    auto q = query(tmp.path(), "cfg");
    EXPECT_EQ(run(q).names, (Names{"visible.cfg"}));

    q.includeHidden = true;
    EXPECT_EQ(run(q).names, (Names{".git/config.cfg", ".hidden.cfg", "visible.cfg"}));
}

TEST(FileSearchTest, FiltersByType) {
    TempDir tmp;
    tmp.writeFile("data/data.csv");
    tmp.writeFile("data-file");

    auto q = query(tmp.path(), "data");
    EXPECT_EQ(run(q).names, (Names{"data", "data-file", "data/data.csv"}));
    q.type = TypeFilter::FilesOnly;
    EXPECT_EQ(run(q).names, (Names{"data-file", "data/data.csv"}));
    q.type = TypeFilter::DirectoriesOnly;
    EXPECT_EQ(run(q).names, (Names{"data"}));
}

TEST(FileSearchTest, StopsAtMaxResults) {
    TempDir tmp;
    for (int i = 0; i < 10; ++i) tmp.writeFile("f" + std::to_string(i));
    auto q = query(tmp.path());
    q.maxResults = 2;
    const auto out = run(q);
    EXPECT_EQ(out.names.size(), 2u);
    EXPECT_EQ(out.stats.matched, 2u);
    EXPECT_TRUE(out.stats.truncated);
}

TEST(FileSearchTest, ExactlyMaxResultsIsNotTruncated) {
    TempDir tmp;
    tmp.writeFile("a");
    tmp.writeFile("b");
    auto q = query(tmp.path());
    q.maxResults = 2;
    const auto out = run(q);
    EXPECT_EQ(out.stats.matched, 2u);
    EXPECT_FALSE(out.stats.truncated);
}

TEST(FileSearchTest, CancellationStopsTheWalk) {
    TempDir tmp;
    for (int i = 0; i < 50; ++i) tmp.writeFile("d" + std::to_string(i) + "/f");
    std::atomic<bool> cancel{false};

    std::size_t seen = 0;
    auto r = FileSearch().search(
        query(tmp.path()),
        [&](const fm::FileEntry&) {
            ++seen;
            cancel = true;
        },
        &cancel);
    ASSERT_TRUE(r.ok());
    EXPECT_TRUE(r.value().cancelled);
    EXPECT_EQ(seen, 1u);
}

TEST(FileSearchTest, UnreadableDirectoryIsCountedAndRestContinues) {
    if (TempDir::runningAsRoot()) GTEST_SKIP() << "root ignores permissions";
    TempDir tmp;
    tmp.writeFile("open/found.txt");
    tmp.writeFile("locked/found.txt");
    tmp.writeFile("zzz/found.txt");
    fs::permissions(tmp / "locked", fs::perms::none);

    auto q = query(tmp.path(), "found");
    const auto out = run(q);
    EXPECT_EQ(out.names, (Names{"open/found.txt", "zzz/found.txt"}));
    EXPECT_EQ(out.stats.unreadable, 1u);
}

TEST(FileSearchTest, SymlinkCyclesTerminate) {
    TempDir tmp;
    tmp.writeFile("a/file.txt");
    fs::create_directory_symlink(tmp / "a", tmp / "a/loop");
    fs::create_directory_symlink(tmp.path(), tmp / "a/up");

    const auto out = run(query(tmp.path(), "loop"));
    EXPECT_EQ(out.names, (Names{"a/loop"})) << "the link matches, but is not entered";

    EXPECT_EQ(run(query(tmp.path(), "file")).names, (Names{"a/file.txt"}));
}

TEST(FileSearchTest, BrokenSymlinksAreReported) {
    TempDir tmp;
    fs::create_symlink("nowhere", tmp / "dangling.lnk");
    const auto out = run(query(tmp.path(), "dangling"));
    EXPECT_EQ(out.names, (Names{"dangling.lnk"}));
}

TEST(FileSearchTest, MissingRootIsNotFound) {
    TempDir tmp;
    auto r = FileSearch().search(query(tmp / "ghost"), [](const fm::FileEntry&) {});
    ASSERT_FALSE(r.ok());
    EXPECT_EQ(r.error().code, ErrorCode::NotFound);
}

TEST(FileSearchTest, RootThatIsAFileIsNotADirectory) {
    TempDir tmp;
    auto r = FileSearch().search(query(tmp.writeFile("f")), [](const fm::FileEntry&) {});
    ASSERT_FALSE(r.ok());
    EXPECT_EQ(r.error().code, ErrorCode::NotADirectory);
}

TEST(FileSearchTest, MatchedEntriesCarryMetadata) {
    TempDir tmp;
    tmp.writeFile("sub/data.bin", "12345");
    std::vector<fm::FileEntry> found;
    auto r = FileSearch().search(query(tmp.path(), "data"),
                                 [&](const fm::FileEntry& e) { found.push_back(e); });
    ASSERT_TRUE(r.ok());
    ASSERT_EQ(found.size(), 1u);
    EXPECT_EQ(found[0].path, tmp / "sub/data.bin");
    EXPECT_EQ(found[0].size, 5u);
    EXPECT_EQ(found[0].extension, "bin");
}

TEST(FileSearchTest, FilterAgreesWithSearch) {
    TempDir tmp;
    tmp.writeFile("report.txt");
    tmp.writeFile("notes.md");
    tmp.writeFile(".report-hidden.txt");
    tmp.mkdir("reports");

    fm::ListOptions all;
    all.showHidden = true;
    const auto listing = fm::FileExplorer().list(tmp.path(), all);
    ASSERT_TRUE(listing.ok());

    for (bool hidden : {false, true}) {
        auto q = query(tmp.path(), "report");
        q.recursive = false;
        q.includeHidden = hidden;

        Names filtered;
        for (const auto& e : FileSearch::filter(listing.value(), q)) filtered.push_back(e.name);
        std::sort(filtered.begin(), filtered.end());
        EXPECT_EQ(filtered, run(q).names);
    }
}
