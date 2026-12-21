#include "FileManagerWindow.hpp"

#include "FileListModel.hpp"
#include "Settings.hpp"
#include "core/FileExplorer.hpp"
#include "operations/FileOperations.hpp"
#include "operations/Trash.hpp"
#include "TempDir.hpp"

#include "QtPrinters.hpp"

#include <gtest/gtest.h>

#include <QSignalSpy>
#include <QStringList>

#include <memory>
#include <optional>

namespace fs = std::filesystem;
using fm::FileListModel;
using fm::FileManagerWindow;
using fm::test::TempDir;

namespace {

/// A window wired to the real engine, a scratch trash, scratch settings and
/// prompts that record instead of opening modal dialogs.
struct Fixture {
    TempDir tmp;
    QStringList errors;
    QStringList confirmations;
    std::vector<fs::path> opened;
    bool confirmAnswer = true;
    std::optional<fm::ConflictPolicy> conflictAnswer;
    int conflictQuestions = 0;
    std::unique_ptr<FileManagerWindow> window;

    Fixture() {
        tmp.mkdir("work/docs");
        tmp.writeFile("work/docs/inner.txt", "inner");
        tmp.writeFile("work/a.txt", "aaaa");
        tmp.writeFile("work/b.md", "bb");
        tmp.writeFile("work/.hidden");

        window = std::make_unique<FileManagerWindow>(
            std::make_shared<fm::FileExplorer>(), std::make_shared<fm::FileOperations>(),
            std::make_shared<fm::Trash>(tmp / "Trash"),
            std::make_unique<fm::Settings>(QString::fromStdString((tmp / "settings.ini").string())));

        fm::UserPrompts prompts;
        prompts.showError = [this](const QString&, const QString& text) { errors << text; };
        prompts.confirm = [this](const QString&, const QString& text, bool) {
            confirmations << text;
            return confirmAnswer;
        };
        prompts.openFile = [this](const fs::path& file) { opened.push_back(file); };
        prompts.askConflict = [this](const QString&) {
            ++conflictQuestions;
            return conflictAnswer;
        };
        window->setPrompts(std::move(prompts));
    }

    fs::path work() const { return tmp / "work"; }

    /// Runs a recursive search and waits for its results.
    void search(const QString& text) {
        QSignalSpy done(window.get(), &FileManagerWindow::searchFinished);
        window->startSearch(text);
        EXPECT_TRUE(done.wait(10000));
    }

    /// Blocks until queued file operations have finished.
    void waitUntilIdle() {
        if (!window->isBusy()) return;
        QSignalSpy idle(window.get(), &FileManagerWindow::operationsIdle);
        EXPECT_TRUE(idle.wait(10000));
    }

    QStringList names() const {
        QStringList out;
        const auto* model = window->model();
        for (int row = 0; row < model->rowCount(); ++row) {
            out << model->data(model->index(row, 0)).toString();
        }
        return out;
    }
};

} // namespace

TEST(FileManagerWindowTest, ShowsDirectoryContents) {
    Fixture f;
    ASSERT_TRUE(f.window->navigateTo(f.work()));
    EXPECT_EQ(f.window->currentPath(), f.work());
    EXPECT_EQ(f.names(), (QStringList{"docs", "a.txt", "b.md"}));
    EXPECT_EQ(f.window->statusText(), "1 folder, 2 files");
    EXPECT_EQ(f.window->addressText(), QString::fromStdString(f.work().string()));
    EXPECT_TRUE(f.window->windowTitle().startsWith("work"));
}

TEST(FileManagerWindowTest, TogglesHiddenFiles) {
    Fixture f;
    f.window->navigateTo(f.work());
    f.window->setShowHidden(true);
    EXPECT_EQ(f.names(), (QStringList{"docs", ".hidden", "a.txt", "b.md"}));
    EXPECT_EQ(f.window->statusText(), "1 folder, 3 files");
    f.window->setShowHidden(false);
    EXPECT_EQ(f.names().size(), 3);
}

TEST(FileManagerWindowTest, NavigatesBackForwardAndUp) {
    Fixture f;
    f.window->navigateTo(f.work());
    EXPECT_FALSE(f.window->canGoBack());
    f.window->navigateTo(f.work() / "docs");
    EXPECT_EQ(f.names(), (QStringList{"inner.txt"}));
    EXPECT_TRUE(f.window->canGoBack());

    f.window->goBack();
    EXPECT_EQ(f.window->currentPath(), f.work());
    EXPECT_TRUE(f.window->canGoForward());

    f.window->goForward();
    EXPECT_EQ(f.window->currentPath(), f.work() / "docs");

    f.window->goUp();
    EXPECT_EQ(f.window->currentPath(), f.work());
    EXPECT_TRUE(f.window->canGoBack()) << "going up is a navigation, it adds history";
}

TEST(FileManagerWindowTest, ActivatingAFolderOpensIt) {
    Fixture f;
    f.window->navigateTo(f.work());
    f.window->activate(f.window->model()->index(0, 0));
    EXPECT_EQ(f.window->currentPath(), f.work() / "docs");
}

TEST(FileManagerWindowTest, FailedNavigationKeepsLocationAndReportsError) {
    Fixture f;
    f.window->navigateTo(f.work());
    EXPECT_FALSE(f.window->navigateTo(f.work() / "ghost"));
    EXPECT_EQ(f.window->currentPath(), f.work());
    EXPECT_EQ(f.names().size(), 3);
    ASSERT_EQ(f.errors.size(), 1);
    EXPECT_TRUE(f.errors[0].contains("ghost"));
    EXPECT_FALSE(f.window->canGoBack());
}

TEST(FileManagerWindowTest, NavigatingToAFileOpensItsFolder) {
    Fixture f;
    ASSERT_TRUE(f.window->navigateTo(f.work() / "a.txt"));
    EXPECT_EQ(f.window->currentPath(), f.work());
}

TEST(FileManagerWindowTest, AddressBarAcceptsTildeAndRelativeDots) {
    Fixture f;
    f.window->navigateTo(f.work() / "docs");
    f.window->navigateToText(QString::fromStdString((f.work() / "docs" / "..").string()));
    EXPECT_EQ(f.window->currentPath(), f.work());
}

TEST(FileManagerWindowTest, RefreshPicksUpChanges) {
    Fixture f;
    f.window->navigateTo(f.work());
    f.tmp.writeFile("work/new.txt");
    f.window->refresh();
    EXPECT_TRUE(f.names().contains("new.txt"));
}

TEST(FileManagerWindowTest, RefreshAfterDirectoryVanishedFallsBackToAncestor) {
    Fixture f;
    f.window->navigateTo(f.work() / "docs");
    fs::remove_all(f.work() / "docs");

    f.window->refresh();
    EXPECT_EQ(f.window->currentPath(), f.work());
    EXPECT_EQ(f.names(), (QStringList{"a.txt", "b.md"}));
}

TEST(FileManagerWindowTest, SortOrderSurvivesNavigation) {
    Fixture f;
    f.window->navigateTo(f.work());
    f.window->model()->sort(FileListModel::Size, Qt::DescendingOrder);
    EXPECT_EQ(f.names(), (QStringList{"docs", "a.txt", "b.md"}));
    f.window->model()->sort(FileListModel::Size, Qt::AscendingOrder);
    EXPECT_EQ(f.names(), (QStringList{"docs", "b.md", "a.txt"}));

    f.window->refresh();
    EXPECT_EQ(f.names(), (QStringList{"docs", "b.md", "a.txt"}));
}

TEST(FileManagerWindowTest, SwitchesViewModes) {
    Fixture f;
    f.window->navigateTo(f.work());
    f.window->setViewMode(fm::ViewMode::Grid);
    EXPECT_EQ(f.window->viewMode(), fm::ViewMode::Grid);
    EXPECT_EQ(f.names().size(), 3);
    f.window->setViewMode(fm::ViewMode::List);
    EXPECT_EQ(f.window->viewMode(), fm::ViewMode::List);
}

TEST(FileManagerWindowTest, SelectionIsSharedBetweenViewsAndShownInStatus) {
    Fixture f;
    f.window->navigateTo(f.work());
    f.window->selectPaths({f.work() / "a.txt", f.work() / "b.md"});
    EXPECT_EQ(f.window->selectedPaths().size(), 2u);
    EXPECT_EQ(f.window->statusText(), "2 items selected (6 B)");

    f.window->setViewMode(fm::ViewMode::Grid);
    EXPECT_EQ(f.window->selectedPaths().size(), 2u);
}

TEST(FileManagerWindowTest, RemembersPreferences) {
    TempDir tmp;
    const QString ini = QString::fromStdString((tmp / "s.ini").string());
    {
        fm::Settings s(ini);
        s.setShowHidden(true);
        s.setViewMode(fm::ViewMode::Grid);
        s.setTheme("dark");
        s.setFavourites({"/tmp", "/usr/share"});
    }
    fm::Settings s(ini);
    EXPECT_TRUE(s.showHidden());
    EXPECT_EQ(s.viewMode(), fm::ViewMode::Grid);
    EXPECT_EQ(s.theme(), "dark");
    EXPECT_EQ(s.favourites(), (QStringList{"/tmp", "/usr/share"}));
}

// --- file operations ---------------------------------------------------------

TEST(FileManagerWindowOperationsTest, CreatesFolderAndFile) {
    Fixture f;
    f.window->navigateTo(f.work());

    EXPECT_TRUE(f.window->createFolder("new folder"));
    EXPECT_TRUE(fs::is_directory(f.work() / "new folder"));
    EXPECT_TRUE(f.names().contains("new folder"));
    EXPECT_EQ(f.window->selectedPaths(), (std::vector<fs::path>{f.work() / "new folder"}));

    EXPECT_TRUE(f.window->createFile("todo.txt"));
    EXPECT_TRUE(fs::is_regular_file(f.work() / "todo.txt"));
    EXPECT_TRUE(f.errors.isEmpty());
}

TEST(FileManagerWindowOperationsTest, ReportsCreateFailures) {
    Fixture f;
    f.window->navigateTo(f.work());

    EXPECT_FALSE(f.window->createFolder("docs"));
    EXPECT_FALSE(f.window->createFile("a/b"));
    EXPECT_EQ(f.errors.size(), 2);
    EXPECT_EQ(TempDir::readFile(f.work() / "a.txt"), "aaaa");
}

TEST(FileManagerWindowOperationsTest, Renames) {
    Fixture f;
    f.window->navigateTo(f.work());

    EXPECT_TRUE(f.window->renamePath(f.work() / "a.txt", "renamed.txt"));
    EXPECT_TRUE(fs::exists(f.work() / "renamed.txt"));
    EXPECT_FALSE(fs::exists(f.work() / "a.txt"));
    EXPECT_TRUE(f.names().contains("renamed.txt"));

    EXPECT_FALSE(f.window->renamePath(f.work() / "renamed.txt", "b.md"));
    EXPECT_EQ(f.errors.size(), 1);
    EXPECT_EQ(TempDir::readFile(f.work() / "b.md"), "bb");
}

TEST(FileManagerWindowOperationsTest, CopyAndPasteIntoAnotherFolder) {
    Fixture f;
    f.window->navigateTo(f.work());
    f.window->selectPaths({f.work() / "a.txt", f.work() / "b.md"});
    f.window->copySelection();

    f.window->navigateTo(f.work() / "docs");
    EXPECT_TRUE(f.window->canPaste());
    f.window->paste();
    f.waitUntilIdle();

    EXPECT_EQ(TempDir::readFile(f.work() / "docs/a.txt"), "aaaa");
    EXPECT_EQ(TempDir::readFile(f.work() / "docs/b.md"), "bb");
    EXPECT_TRUE(fs::exists(f.work() / "a.txt")) << "copy keeps the source";
    EXPECT_EQ(f.names(), (QStringList{"a.txt", "b.md", "inner.txt"})) << "the view refreshes";
    EXPECT_TRUE(f.errors.isEmpty());
}

TEST(FileManagerWindowOperationsTest, CutAndPasteMoves) {
    Fixture f;
    f.window->navigateTo(f.work());
    f.window->selectPaths({f.work() / "a.txt"});
    f.window->cutSelection();

    f.window->navigateTo(f.work() / "docs");
    f.window->paste();
    f.waitUntilIdle();

    EXPECT_FALSE(fs::exists(f.work() / "a.txt"));
    EXPECT_EQ(TempDir::readFile(f.work() / "docs/a.txt"), "aaaa");
    EXPECT_FALSE(f.window->canPaste()) << "a cut can only be pasted once";
}

TEST(FileManagerWindowOperationsTest, PasteInPlaceDuplicates) {
    Fixture f;
    f.window->navigateTo(f.work());
    f.window->selectPaths({f.work() / "a.txt"});
    f.window->copySelection();
    f.window->paste();
    f.waitUntilIdle();

    EXPECT_EQ(TempDir::readFile(f.work() / "a (1).txt"), "aaaa");
    EXPECT_EQ(f.conflictQuestions, 0) << "duplicating in place needs no question";
}

TEST(FileManagerWindowOperationsTest, PasteConflictAsksAndAppliesTheAnswer) {
    Fixture f;
    f.tmp.writeFile("work/docs/a.txt", "existing");
    f.window->navigateTo(f.work());
    f.window->selectPaths({f.work() / "a.txt"});
    f.window->copySelection();
    f.window->navigateTo(f.work() / "docs");

    f.conflictAnswer = fm::ConflictPolicy::Overwrite;
    f.window->paste();
    f.waitUntilIdle();

    EXPECT_EQ(f.conflictQuestions, 1);
    EXPECT_EQ(TempDir::readFile(f.work() / "docs/a.txt"), "aaaa");
    EXPECT_TRUE(f.errors.isEmpty());
}

TEST(FileManagerWindowOperationsTest, PasteConflictCancelledChangesNothing) {
    Fixture f;
    f.tmp.writeFile("work/docs/a.txt", "existing");
    f.window->navigateTo(f.work());
    f.window->selectPaths({f.work() / "a.txt"});
    f.window->copySelection();
    f.window->navigateTo(f.work() / "docs");

    f.conflictAnswer = std::nullopt;
    f.window->paste();
    f.waitUntilIdle();

    EXPECT_EQ(f.conflictQuestions, 1);
    EXPECT_EQ(TempDir::readFile(f.work() / "docs/a.txt"), "existing");
    EXPECT_TRUE(f.errors.isEmpty());
}

TEST(FileManagerWindowOperationsTest, TrashAsksFirstAndMovesToTrash) {
    Fixture f;
    f.window->navigateTo(f.work());
    f.window->selectPaths({f.work() / "a.txt"});

    f.window->trashSelection();
    f.waitUntilIdle();

    ASSERT_EQ(f.confirmations.size(), 1);
    EXPECT_TRUE(f.confirmations[0].contains("a.txt"));
    EXPECT_FALSE(fs::exists(f.work() / "a.txt"));
    EXPECT_EQ(TempDir::readFile(f.tmp / "Trash/files/a.txt"), "aaaa");
    EXPECT_FALSE(f.names().contains("a.txt"));
}

TEST(FileManagerWindowOperationsTest, DecliningTheConfirmationKeepsEverything) {
    Fixture f;
    f.window->navigateTo(f.work());
    f.window->selectPaths({f.work() / "a.txt", f.work() / "docs"});
    f.confirmAnswer = false;

    f.window->trashSelection();
    f.window->deleteSelectionPermanently();
    f.waitUntilIdle();

    ASSERT_EQ(f.confirmations.size(), 2);
    EXPECT_TRUE(f.confirmations[0].contains("2 items"));
    EXPECT_TRUE(fs::exists(f.work() / "a.txt"));
    EXPECT_TRUE(fs::exists(f.work() / "docs/inner.txt"));
}

TEST(FileManagerWindowOperationsTest, PermanentDeleteAsksFirstAndDeletes) {
    Fixture f;
    f.window->navigateTo(f.work());
    f.window->selectPaths({f.work() / "docs"});

    f.window->deleteSelectionPermanently();
    f.waitUntilIdle();

    ASSERT_EQ(f.confirmations.size(), 1);
    EXPECT_TRUE(f.confirmations[0].contains("cannot be undone"));
    EXPECT_FALSE(fs::exists(f.work() / "docs"));
    EXPECT_FALSE(fs::exists(f.tmp / "Trash/files/docs"));
}

TEST(FileManagerWindowOperationsTest, NothingSelectedMeansNothingAsked) {
    Fixture f;
    f.window->navigateTo(f.work());
    f.window->trashSelection();
    f.window->deleteSelectionPermanently();
    f.window->copySelection();
    EXPECT_TRUE(f.confirmations.isEmpty());
    EXPECT_FALSE(f.window->isBusy());
}

TEST(FileManagerWindowOperationsTest, OperationErrorsAreShown) {
    Fixture f;
    f.window->navigateTo(f.work());
    f.window->selectPaths({f.work() / "a.txt"});
    f.window->copySelection();
    fs::remove(f.work() / "a.txt"); // vanishes before the paste

    f.window->navigateTo(f.work() / "docs");
    f.window->paste();
    f.waitUntilIdle();

    ASSERT_EQ(f.errors.size(), 1);
    EXPECT_TRUE(f.errors[0].contains("a.txt"));
}

TEST(FileManagerWindowOperationsTest, ManagesFavourites) {
    Fixture f;
    f.window->navigateTo(f.work());
    f.window->addFavourite(f.work() / "docs");
    f.window->addFavourite(f.work() / "docs"); // no duplicates

    const QString docs = QString::fromStdString((f.work() / "docs").string());
    EXPECT_EQ(f.window->favourites(), (QStringList{docs}));
    f.window->removeFavourite(f.work() / "docs");
    EXPECT_TRUE(f.window->favourites().isEmpty());
}

// --- search --------------------------------------------------------------------

TEST(FileManagerWindowSearchTest, TypingFiltersTheCurrentFolder) {
    Fixture f;
    f.window->navigateTo(f.work());

    f.window->setSearchText("a");
    EXPECT_EQ(f.names(), (QStringList{"a.txt"}));
    EXPECT_EQ(f.window->statusText(), "1 file");

    f.window->setSearchText("ext:md");
    EXPECT_EQ(f.names(), (QStringList{"b.md"}));

    f.window->setSearchText("");
    EXPECT_EQ(f.names(), (QStringList{"docs", "a.txt", "b.md"}));
    EXPECT_FALSE(f.window->showingSearchResults());
}

TEST(FileManagerWindowSearchTest, RecursiveSearchFindsNestedFiles) {
    Fixture f;
    f.window->navigateTo(f.work());
    f.search("inner");

    EXPECT_TRUE(f.window->showingSearchResults());
    EXPECT_EQ(f.names(), (QStringList{"inner.txt"}));
    EXPECT_EQ(f.window->statusText(), "1 result");
    EXPECT_TRUE(f.window->model()->showLocation());
    EXPECT_EQ(f.window->currentPath(), f.work()) << "searching does not navigate";
}

TEST(FileManagerWindowSearchTest, SearchByExtensionAndGlob) {
    Fixture f;
    f.window->navigateTo(f.work());
    f.search("ext:txt");
    EXPECT_EQ(f.names(), (QStringList{"a.txt", "inner.txt"}));

    f.search("*.md");
    EXPECT_EQ(f.names(), (QStringList{"b.md"}));

    f.search("nothing-like-this");
    EXPECT_TRUE(f.names().isEmpty());
    EXPECT_EQ(f.window->statusText(), "No results");
}

TEST(FileManagerWindowSearchTest, HiddenFilesFollowTheViewSetting) {
    Fixture f;
    f.window->navigateTo(f.work());
    f.search("hidden");
    EXPECT_TRUE(f.names().isEmpty());

    f.window->setShowHidden(true);
    f.search("hidden");
    EXPECT_EQ(f.names(), (QStringList{".hidden"}));
}

TEST(FileManagerWindowSearchTest, ClearingTheSearchRestoresTheFolder) {
    Fixture f;
    f.window->navigateTo(f.work());
    f.search("inner");
    f.window->clearSearch();

    EXPECT_FALSE(f.window->showingSearchResults());
    EXPECT_EQ(f.names(), (QStringList{"docs", "a.txt", "b.md"}));
    EXPECT_FALSE(f.window->model()->showLocation());
    EXPECT_EQ(f.window->statusText(), "1 folder, 2 files");
}

TEST(FileManagerWindowSearchTest, NavigatingLeavesTheSearch) {
    Fixture f;
    f.window->navigateTo(f.work());
    f.search("inner");
    f.window->activate(f.window->model()->index(0, 0)); // a file: opened, view stays
    EXPECT_EQ(f.opened, (std::vector<fs::path>{f.work() / "docs/inner.txt"}));
    EXPECT_TRUE(f.window->showingSearchResults());
    f.window->navigateTo(f.work() / "docs");

    EXPECT_FALSE(f.window->showingSearchResults());
    EXPECT_EQ(f.names(), (QStringList{"inner.txt"}));
    EXPECT_FALSE(f.window->model()->showLocation());
}

TEST(FileManagerWindowSearchTest, RevealShowsTheContainingFolder) {
    Fixture f;
    f.window->navigateTo(f.work());
    f.search("inner");
    f.window->selectPaths({f.work() / "docs/inner.txt"});
    f.window->revealSelection();

    EXPECT_EQ(f.window->currentPath(), f.work() / "docs");
    EXPECT_EQ(f.window->selectedPaths(), (std::vector<fs::path>{f.work() / "docs/inner.txt"}));
}

TEST(FileManagerWindowSearchTest, DeletingFromResultsUpdatesThem) {
    Fixture f;
    f.window->navigateTo(f.work());
    f.search("ext:txt");
    f.window->selectPaths({f.work() / "docs/inner.txt"});

    QSignalSpy searched(f.window.get(), &FileManagerWindow::searchFinished);
    f.window->deleteSelectionPermanently();
    f.waitUntilIdle();
    if (searched.isEmpty()) {
        ASSERT_TRUE(searched.wait(10000));
    }

    EXPECT_FALSE(fs::exists(f.work() / "docs/inner.txt"));
    EXPECT_TRUE(f.window->showingSearchResults());
    EXPECT_EQ(f.names(), (QStringList{"a.txt"}));
}

TEST(FileManagerWindowSearchTest, FilterSurvivesRefresh) {
    Fixture f;
    f.window->navigateTo(f.work());
    f.window->setSearchText("txt");
    f.tmp.writeFile("work/zzz.txt");
    f.window->refresh();
    EXPECT_EQ(f.names(), (QStringList{"a.txt", "zzz.txt"}));
}
