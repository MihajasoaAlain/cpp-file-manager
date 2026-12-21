#pragma once

#include "Settings.hpp"
#include "ThemeManager.hpp"
#include "core/FileExplorer.hpp"
#include "navigation/NavigationManager.hpp"
#include "operations/FileOperations.hpp"
#include "operations/Trash.hpp"

#include <QMainWindow>
#include <QModelIndex>
#include <QString>

#include <filesystem>
#include <functional>
#include <memory>
#include <vector>

class QAction;
class QLabel;
class QLineEdit;
class QListView;
class QListWidget;
class QListWidgetItem;
class QSplitter;
class QStackedWidget;
class QTreeView;

namespace fm {

class FileListModel;

/// The modal questions the window asks. Replaceable so that tests can answer
/// them without opening dialogs.
struct UserPrompts {
    std::function<void(const QString& title, const QString& text)> showError;
    /// `destructive` marks questions whose safe answer is "no".
    std::function<bool(const QString& title, const QString& text, bool destructive)> confirm;
};

/// The main window. It owns widgets and translates user gestures into calls
/// on the engine interfaces it is given; it contains no filesystem logic.
class FileManagerWindow : public QMainWindow {
    Q_OBJECT

public:
    FileManagerWindow(std::shared_ptr<IFileExplorer> explorer,
                      std::shared_ptr<IFileOperations> operations, std::shared_ptr<Trash> trash,
                      std::unique_ptr<Settings> settings, QWidget* parent = nullptr);
    ~FileManagerWindow() override;

    void setPrompts(UserPrompts prompts);

    /// Shows `path` (the containing folder when it is a file). Returns false
    /// and reports the error when it cannot be listed; the current location
    /// is then kept.
    bool navigateTo(const std::filesystem::path& path, bool addToHistory = true);
    /// Like navigateTo, for text typed in the address bar: expands "~" and
    /// resolves relative paths against the current location.
    bool navigateToText(const QString& text);

    const std::filesystem::path& currentPath() const { return current_; }
    bool canGoBack() const { return navigation_.canGoBack(); }
    bool canGoForward() const { return navigation_.canGoForward(); }

    FileListModel* model() const { return model_; }
    QString statusText() const;
    QString addressText() const;

    ViewMode viewMode() const { return viewMode_; }
    std::vector<std::filesystem::path> selectedPaths() const;
    void selectPaths(const std::vector<std::filesystem::path>& paths);

public slots:
    void goBack();
    void goForward();
    void goUp();
    void goHome();
    void refresh();
    void activate(const QModelIndex& index);
    void setShowHidden(bool show);
    void setViewMode(fm::ViewMode mode);
    void setTheme(fm::ThemeManager::Theme theme);

protected:
    void closeEvent(QCloseEvent* event) override;

private:
    void createActions();
    void createMenus();
    void createToolBar();
    void createCentralWidget();
    void createStatusBar();
    void populateSidebar();
    void restoreSettings();

    ListOptions listOptions() const;
    /// Lists `path` and shows the result; no history, no error dialog.
    Result<bool> load(const std::filesystem::path& path);
    void showEntries(const std::filesystem::path& path, std::vector<FileEntry> entries);
    void updateNavigationActions();
    void updateStatus();
    void highlightSidebar();
    void onSidebarItemActivated(QListWidgetItem* item);
    void onSortIndicatorChanged();
    void reportError(const QString& title, const Error& error);

    std::shared_ptr<IFileExplorer> explorer_;
    std::shared_ptr<IFileOperations> operations_;
    std::shared_ptr<Trash> trash_;
    std::unique_ptr<Settings> settings_;
    UserPrompts prompts_;

    NavigationManager navigation_;
    std::filesystem::path current_;
    bool showHidden_ = false;
    ViewMode viewMode_ = ViewMode::List;
    ThemeManager::Theme theme_ = ThemeManager::Theme::Light;

    FileListModel* model_ = nullptr;
    QTreeView* listView_ = nullptr;
    QListView* gridView_ = nullptr;
    QStackedWidget* views_ = nullptr;
    QListWidget* sidebar_ = nullptr;
    QSplitter* splitter_ = nullptr;
    QLineEdit* addressBar_ = nullptr;
    QLineEdit* searchBar_ = nullptr;
    QLabel* statusLabel_ = nullptr;

    QAction* backAction_ = nullptr;
    QAction* forwardAction_ = nullptr;
    QAction* upAction_ = nullptr;
    QAction* homeAction_ = nullptr;
    QAction* refreshAction_ = nullptr;
    QAction* listViewAction_ = nullptr;
    QAction* gridViewAction_ = nullptr;
    QAction* hiddenAction_ = nullptr;
    QAction* darkThemeAction_ = nullptr;
    QAction* focusAddressAction_ = nullptr;
    QAction* focusSearchAction_ = nullptr;
    QAction* quitAction_ = nullptr;
};

} // namespace fm
