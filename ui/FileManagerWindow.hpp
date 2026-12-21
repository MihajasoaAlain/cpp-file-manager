#pragma once

#include "FileOperationWorker.hpp"
#include "SearchWorker.hpp"
#include "Settings.hpp"
#include "ThemeManager.hpp"
#include "core/FileExplorer.hpp"
#include "navigation/NavigationManager.hpp"
#include "operations/FileOperations.hpp"
#include "operations/Trash.hpp"

#include <QMainWindow>
#include <QModelIndex>
#include <QString>
#include <QStringList>
#include <QThread>

#include <deque>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <vector>

class QAction;
class QLabel;
class QLineEdit;
class QListView;
class QListWidget;
class QListWidgetItem;
class QPoint;
class QProgressBar;
class QToolButton;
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
    /// Asks for a name; nullopt when the user cancels.
    std::function<std::optional<QString>(const QString& title, const QString& label,
                                         const QString& initial)>
        askText;
    /// Asks what to do about items that already exist at the destination;
    /// nullopt cancels them.
    std::function<std::optional<ConflictPolicy>(const QString& description)> askConflict;
    /// Opens a file with the desktop's default application.
    std::function<void(const std::filesystem::path& file)> openFile;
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

    // --- file operations. The public functions below do the work without
    // asking for names; the matching menu actions prompt first.
    bool createFolder(const QString& name);
    bool createFile(const QString& name);
    bool renamePath(const std::filesystem::path& path, const QString& newName);
    bool canPaste() const;
    /// True while a copy, move or delete is running or queued.
    bool isBusy() const { return busy_ || !pending_.empty(); }

    // --- search
    /// Sets the search field, which filters the current folder as you type.
    void setSearchText(const QString& text);
    /// Searches below the current folder in the background; what Enter does
    /// in the search field. Results replace the folder contents.
    void startSearch(const QString& text);
    /// Leaves filter or search-result mode and shows the folder again.
    void clearSearch();
    bool showingSearchResults() const { return mode_ == ContentMode::Results; }

    QStringList favourites() const;
    void addFavourite(const std::filesystem::path& folder);
    void removeFavourite(const std::filesystem::path& folder);

signals:
    void operationRequested(const fm::OperationRequest& request);
    /// Emitted when the last running or queued operation has finished.
    void operationsIdle();
    void searchRequested(const fm::SearchQuery& query, quint64 generation);
    /// Emitted when the newest search has delivered all its results.
    void searchFinished();

public slots:
    void copySelection();
    void cutSelection();
    void paste();
    /// Moves the selection to the trash, after confirmation.
    void trashSelection();
    /// Deletes the selection for good, after confirmation.
    void deleteSelectionPermanently();
    void newFolder();
    void newFile();
    void renameSelected();
    /// Opens the folder containing the selected item and selects it there.
    void revealSelection();
    void showProperties();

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

    void createOperationActions();
    void startWorker();
    void enqueue(OperationRequest request, bool atFront = false);
    void startNextOperation();
    void onOperationProgress(quint64 bytesDone, quint64 bytesTotal, int itemsDone, int itemsTotal,
                             const QString& currentItem);
    void onOperationFinished(const fm::OperationRequest& request,
                             const fm::OperationReport& report);
    void setClipboard(const std::vector<std::filesystem::path>& paths, bool cut);
    void updateActionStates();
    void showContextMenu(const QPoint& position);
    void showSidebarContextMenu(const QPoint& position);

    /// What the views currently show.
    enum class ContentMode {
        Folder,  ///< the whole current folder
        Filter,  ///< the current folder narrowed by the search field
        Results, ///< results of a recursive search
    };
    void createSearchActions();
    void startSearchWorker();
    void onSearchTextChanged(const QString& text);
    void applyFilter(const QString& text);
    void leaveSearch();
    void onSearchMatches(quint64 generation, const fm::EntryBatch& entries);
    void onSearchFinished(quint64 generation, const fm::SearchStats& stats);
    void onSearchFailed(quint64 generation, const QString& message);
    void updateTitle();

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

    QAction* openAction_ = nullptr;
    QAction* cutAction_ = nullptr;
    QAction* copyAction_ = nullptr;
    QAction* pasteAction_ = nullptr;
    QAction* renameAction_ = nullptr;
    QAction* trashAction_ = nullptr;
    QAction* deleteAction_ = nullptr;
    QAction* newFolderAction_ = nullptr;
    QAction* newFileAction_ = nullptr;
    QAction* selectAllAction_ = nullptr;
    QAction* addFavouriteAction_ = nullptr;

    // Asynchronous operations: one worker on one thread, fed from a queue.
    QThread workerThread_;
    FileOperationWorker* worker_ = nullptr; ///< lives on workerThread_, deleted with it
    std::deque<OperationRequest> pending_;
    bool busy_ = false;
    QLabel* progressLabel_ = nullptr;
    QProgressBar* progressBar_ = nullptr;
    QToolButton* cancelButton_ = nullptr;

    // Search: its own worker thread, so that a long search and a long copy
    // do not wait for each other.
    static constexpr std::size_t kMaxSearchResults = 10000;
    ContentMode mode_ = ContentMode::Folder;
    std::vector<FileEntry> folderEntries_; ///< unfiltered listing of current_
    QThread searchThread_;
    SearchWorker* searchWorker_ = nullptr; ///< lives on searchThread_
    quint64 searchGeneration_ = 0;
    QString searchStatus_;
    QAction* recursiveSearchAction_ = nullptr;
    QAction* revealAction_ = nullptr;
    QAction* propertiesAction_ = nullptr;
};

} // namespace fm
