#include "PropertiesDialog.hpp"
#include "SearchWorker.hpp"

#include "QtPrinters.hpp"
#include "TempDir.hpp"

#include <gtest/gtest.h>

#include <QSignalSpy>
#include <QThread>

#include <algorithm>
#include <string>
#include <vector>

namespace fs = std::filesystem;
using fm::test::TempDir;

using Strings = std::vector<std::string>;

TEST(ParseSearchTextTest, SplitsNameAndExtensions) {
    const auto q = fm::parseSearchText("report ext:txt,md");
    EXPECT_EQ(q.namePattern, "report");
    EXPECT_EQ(q.extensions, (Strings{"txt", "md"}));
}

TEST(ParseSearchTextTest, ExtensionOnly) {
    const auto q = fm::parseSearchText("ext:.CPP");
    EXPECT_TRUE(q.namePattern.empty());
    EXPECT_EQ(q.extensions, (Strings{"cpp"}));
}

TEST(ParseSearchTextTest, KeepsSpacesInsideTheName) {
    const auto q = fm::parseSearchText("  annual report  EXT:pdf  2024 ");
    EXPECT_EQ(q.namePattern, "annual report 2024");
    EXPECT_EQ(q.extensions, (Strings{"pdf"}));
}

TEST(ParseSearchTextTest, PlainTextAndGlobs) {
    EXPECT_EQ(fm::parseSearchText("*.txt").namePattern, "*.txt");
    EXPECT_TRUE(fm::parseSearchText("*.txt").extensions.empty());
    EXPECT_TRUE(fm::parseSearchText("   ").namePattern.empty());
    EXPECT_EQ(fm::parseSearchText("ext:").namePattern, "");
}

TEST(ParseSearchTextTest, MergesSeveralExtensionTokens) {
    EXPECT_EQ(fm::parseSearchText("ext:cpp ext:hpp ext:cpp").extensions, (Strings{"cpp", "hpp"}));
}

namespace {

struct SearchFixture {
    TempDir tmp;
    QThread thread;
    fm::SearchWorker* worker = new fm::SearchWorker;

    SearchFixture() {
        worker->moveToThread(&thread);
        QObject::connect(&thread, &QThread::finished, worker, &QObject::deleteLater);
        thread.start();
    }
    ~SearchFixture() {
        worker->cancelAll();
        thread.quit();
        thread.wait();
    }

    void start(fm::SearchQuery query, quint64 generation) {
        worker->setCurrentGeneration(generation);
        QMetaObject::invokeMethod(worker, "start", Qt::QueuedConnection,
                                  Q_ARG(fm::SearchQuery, query), Q_ARG(quint64, generation));
    }
};

Strings namesIn(const QSignalSpy& matches, quint64 generation) {
    Strings names;
    for (const auto& call : matches) {
        if (call.at(0).toULongLong() != generation) continue;
        for (const auto& entry : call.at(1).value<fm::EntryBatch>()) names.push_back(entry.name);
    }
    std::sort(names.begin(), names.end());
    return names;
}

} // namespace

TEST(SearchWorkerTest, StreamsMatchesThenFinishes) {
    SearchFixture f;
    f.tmp.writeFile("a/report.txt");
    f.tmp.writeFile("b/c/report-final.txt");
    f.tmp.writeFile("notes.md");

    QSignalSpy matches(f.worker, &fm::SearchWorker::matches);
    QSignalSpy finished(f.worker, &fm::SearchWorker::finished);

    fm::SearchQuery q = fm::parseSearchText("report");
    q.root = f.tmp.path();
    f.start(q, 7);
    ASSERT_TRUE(finished.wait(10000));

    EXPECT_EQ(finished.first().at(0).toULongLong(), 7u);
    const auto stats = finished.first().at(1).value<fm::SearchStats>();
    EXPECT_EQ(stats.matched, 2u);
    EXPECT_FALSE(stats.cancelled);
    EXPECT_EQ(namesIn(matches, 7), (Strings{"report-final.txt", "report.txt"}));
}

TEST(SearchWorkerTest, MissingRootReportsFailure) {
    SearchFixture f;
    QSignalSpy failed(f.worker, &fm::SearchWorker::failed);
    fm::SearchQuery q;
    q.root = f.tmp / "ghost";
    f.start(q, 1);
    ASSERT_TRUE(failed.wait(10000));
    EXPECT_EQ(failed.first().at(0).toULongLong(), 1u);
}

TEST(SearchWorkerTest, SupersededSearchIsSkipped) {
    SearchFixture f;
    f.tmp.writeFile("old.txt");
    f.tmp.writeFile("new.md");

    QSignalSpy matches(f.worker, &fm::SearchWorker::matches);
    QSignalSpy finished(f.worker, &fm::SearchWorker::finished);

    fm::SearchQuery first = fm::parseSearchText("old");
    first.root = f.tmp.path();
    fm::SearchQuery second = fm::parseSearchText("new");
    second.root = f.tmp.path();

    // Both are queued before the worker thread gets to run either; by then
    // generation 2 is current, so generation 1 must do nothing.
    f.worker->setCurrentGeneration(1);
    QMetaObject::invokeMethod(f.worker, "start", Qt::QueuedConnection,
                              Q_ARG(fm::SearchQuery, first), Q_ARG(quint64, quint64{1}));
    f.start(second, 2);

    ASSERT_TRUE(finished.wait(10000));
    while (finished.count() < 1 || finished.last().at(0).toULongLong() != 2u) {
        ASSERT_TRUE(finished.wait(10000));
    }
    EXPECT_EQ(namesIn(matches, 2), (Strings{"new.md"}));
}

// --- properties --------------------------------------------------------------

TEST(PropertiesDialogTest, ShowsFileProperties) {
    TempDir tmp;
    const auto file = tmp.writeFile("report.txt", "1234");
    fs::permissions(file, fs::perms::owner_read | fs::perms::owner_write);

    fm::PropertiesDialog dialog({file});
    EXPECT_EQ(dialog.value("Name"), "report.txt");
    EXPECT_EQ(dialog.value("Location"), QString::fromStdString(tmp.path().string()));
    EXPECT_EQ(dialog.value("Type"), "TXT file");
    EXPECT_EQ(dialog.value("Size"), "4 B (4 bytes)");
    EXPECT_EQ(dialog.value("Permissions"), "-rw------- (600)");
    EXPECT_FALSE(dialog.value("Owner").isEmpty());
    EXPECT_FALSE(dialog.value("Group").isEmpty());
    EXPECT_FALSE(dialog.value("Modified").isEmpty());
    EXPECT_TRUE(dialog.value("Link target").isEmpty());
}

TEST(PropertiesDialogTest, ShowsSymlinkTarget) {
    TempDir tmp;
    tmp.writeFile("real");
    fs::create_symlink("real", tmp / "link");

    fm::PropertiesDialog dialog({tmp / "link"});
    EXPECT_EQ(dialog.value("Type"), "Symbolic link");
    EXPECT_EQ(dialog.value("Link target"), "real");
}

TEST(PropertiesDialogTest, ComputesFolderSizeInBackground) {
    TempDir tmp;
    tmp.writeFile("folder/a", std::string(1000, 'x'));
    tmp.writeFile("folder/sub/b", std::string(24, 'x'));

    fm::PropertiesDialog dialog({tmp / "folder"});
    EXPECT_EQ(dialog.value("Type"), "Folder");
    if (dialog.value("Size") != "1.0 KiB (1024 bytes)") {
        QSignalSpy ready(&dialog, &fm::PropertiesDialog::sizeComputed);
        ASSERT_TRUE(ready.wait(10000));
    }
    EXPECT_EQ(dialog.value("Size"), "1.0 KiB (1024 bytes)");
}

TEST(PropertiesDialogTest, SummarisesSeveralItems) {
    TempDir tmp;
    const auto a = tmp.writeFile("a", std::string(10, 'x'));
    tmp.writeFile("d/b", std::string(20, 'x'));

    fm::PropertiesDialog dialog({a, tmp / "d"});
    EXPECT_EQ(dialog.value("Name"), "2 items");
    QSignalSpy ready(&dialog, &fm::PropertiesDialog::sizeComputed);
    if (dialog.value("Size") != "30 B (30 bytes)") {
        ASSERT_TRUE(ready.wait(10000));
    }
    EXPECT_EQ(dialog.value("Size"), "30 B (30 bytes)");
}

TEST(PropertiesDialogTest, MissingItemShowsTheError) {
    TempDir tmp;
    fm::PropertiesDialog dialog({tmp / "ghost"});
    EXPECT_EQ(dialog.value("Name"), "ghost");
    EXPECT_FALSE(dialog.value("Error").isEmpty());
}

TEST(PropertiesDialogTest, ClosingWhileComputingDoesNotCrash) {
    TempDir tmp;
    for (int i = 0; i < 200; ++i) tmp.writeFile("big/d" + std::to_string(i) + "/f", "x");
    { fm::PropertiesDialog dialog({tmp / "big"}); }
    SUCCEED();
}
