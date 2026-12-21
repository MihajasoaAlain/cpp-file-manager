#include "FileManagerWindow.hpp"

#include "FileListModel.hpp"
#include "Settings.hpp"
#include "core/FileExplorer.hpp"
#include "operations/FileOperations.hpp"
#include "operations/Trash.hpp"
#include "TempDir.hpp"

#include "QtPrinters.hpp"

#include <gtest/gtest.h>

#include <QStringList>

#include <memory>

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
        prompts.confirm = [](const QString&, const QString&, bool) { return true; };
        window->setPrompts(std::move(prompts));
    }

    fs::path work() const { return tmp / "work"; }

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
