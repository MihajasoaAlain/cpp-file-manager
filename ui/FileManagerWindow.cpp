#include "FileManagerWindow.hpp"

#include "FileListModel.hpp"
#include "QtPath.hpp"
#include "core/FileMetadata.hpp"
#include "core/PathUtils.hpp"

#include <QAction>
#include <QActionGroup>
#include <QApplication>
#include <QCloseEvent>
#include <QDesktopServices>
#include <QHeaderView>
#include <QItemSelectionModel>
#include <QLabel>
#include <QLineEdit>
#include <QListView>
#include <QListWidget>
#include <QMenu>
#include <QMenuBar>
#include <QMessageBox>
#include <QProgressBar>
#include <QSplitter>
#include <QStackedWidget>
#include <QStandardPaths>
#include <QStatusBar>
#include <QStyle>
#include <QToolBar>
#include <QToolButton>
#include <QTreeView>
#include <QUrl>

#include <set>

namespace fs = std::filesystem;

namespace fm {

namespace {

const int kSidebarPathRole = Qt::UserRole + 1;
const int kSidebarFavouriteRole = Qt::UserRole + 2;

QIcon themeIcon(const char* name, QStyle::StandardPixmap fallback) {
    return QIcon::fromTheme(QLatin1String(name), QApplication::style()->standardIcon(fallback));
}

/// "1 file" / "3 files". English plural forms without a translation file.
QString counted(int n, const char* singular, const char* plural) {
    return QStringLiteral("%1 %2").arg(n).arg(QLatin1String(n == 1 ? singular : plural));
}

} // namespace

QString countedNoun(int n, const char* singular, const char* plural) {
    return counted(n, singular, plural);
}

namespace {

QString describe(const Error& error) {
    return QStringLiteral("%1\n\n%2: %3")
        .arg(toQString(error.path), QString::fromUtf8(toString(error.code).data(),
                                                       qsizetype(toString(error.code).size())),
             QString::fromStdString(error.message));
}

} // namespace

FileManagerWindow::FileManagerWindow(std::shared_ptr<IFileExplorer> explorer,
                                     std::shared_ptr<IFileOperations> operations,
                                     std::shared_ptr<Trash> trash,
                                     std::unique_ptr<Settings> settings, QWidget* parent)
    : QMainWindow(parent),
      explorer_(std::move(explorer)),
      operations_(std::move(operations)),
      trash_(std::move(trash)),
      settings_(std::move(settings)) {
    prompts_.showError = [this](const QString& title, const QString& text) {
        QMessageBox::warning(this, title, text);
    };
    prompts_.openFile = [](const fs::path& file) {
        // Hands the file to the desktop's default application.
        QDesktopServices::openUrl(QUrl::fromLocalFile(toQString(file)));
    };
    prompts_.confirm = [this](const QString& title, const QString& text, bool destructive) {
        QMessageBox box(destructive ? QMessageBox::Warning : QMessageBox::Question, title, text,
                        QMessageBox::Yes | QMessageBox::Cancel, this);
        // The safe answer is the one Enter gives.
        box.setDefaultButton(destructive ? QMessageBox::Cancel : QMessageBox::Yes);
        return box.exec() == QMessageBox::Yes;
    };

    setWindowTitle(tr("File Manager"));
    resize(1100, 680);

    model_ = new FileListModel(this);
    createActions();
    createOperationActions();
    createSearchActions();
    createMenus();
    createToolBar();
    createCentralWidget();
    createStatusBar();
    populateSidebar();
    restoreSettings();
    startWorker();
    startSearchWorker();
    updateNavigationActions();
    updateActionStates();
}

FileManagerWindow::~FileManagerWindow() {
    // Stop any running operation at its next checkpoint, then let the thread
    // finish; the worker is deleted by the thread's finished() signal.
    worker_->cancel();
    workerThread_.quit();
    workerThread_.wait();
    searchWorker_->cancelAll();
    searchThread_.quit();
    searchThread_.wait();
}

void FileManagerWindow::setPrompts(UserPrompts prompts) {
    if (prompts.showError) prompts_.showError = std::move(prompts.showError);
    if (prompts.confirm) prompts_.confirm = std::move(prompts.confirm);
    if (prompts.askText) prompts_.askText = std::move(prompts.askText);
    if (prompts.askConflict) prompts_.askConflict = std::move(prompts.askConflict);
    if (prompts.openFile) prompts_.openFile = std::move(prompts.openFile);
}

// --- construction ----------------------------------------------------------

void FileManagerWindow::createActions() {
    backAction_ = new QAction(themeIcon("go-previous", QStyle::SP_ArrowBack), tr("Back"), this);
    backAction_->setShortcut(QKeySequence(Qt::ALT | Qt::Key_Left));
    connect(backAction_, &QAction::triggered, this, &FileManagerWindow::goBack);

    forwardAction_ = new QAction(themeIcon("go-next", QStyle::SP_ArrowForward), tr("Forward"), this);
    forwardAction_->setShortcut(QKeySequence(Qt::ALT | Qt::Key_Right));
    connect(forwardAction_, &QAction::triggered, this, &FileManagerWindow::goForward);

    upAction_ = new QAction(themeIcon("go-up", QStyle::SP_ArrowUp), tr("Parent Folder"), this);
    upAction_->setShortcuts({QKeySequence(Qt::ALT | Qt::Key_Up), QKeySequence(Qt::Key_Backspace)});
    connect(upAction_, &QAction::triggered, this, &FileManagerWindow::goUp);

    homeAction_ = new QAction(themeIcon("go-home", QStyle::SP_DirHomeIcon), tr("Home"), this);
    homeAction_->setShortcut(QKeySequence(Qt::ALT | Qt::Key_Home));
    connect(homeAction_, &QAction::triggered, this, &FileManagerWindow::goHome);

    refreshAction_ = new QAction(themeIcon("view-refresh", QStyle::SP_BrowserReload), tr("Refresh"), this);
    refreshAction_->setShortcuts({QKeySequence(Qt::Key_F5), QKeySequence(Qt::CTRL | Qt::Key_R)});
    connect(refreshAction_, &QAction::triggered, this, &FileManagerWindow::refresh);

    auto* viewGroup = new QActionGroup(this);
    listViewAction_ = new QAction(themeIcon("view-list-details", QStyle::SP_FileDialogDetailedView),
                                  tr("List View"), viewGroup);
    listViewAction_->setCheckable(true);
    listViewAction_->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_1));
    connect(listViewAction_, &QAction::triggered, this, [this] { setViewMode(ViewMode::List); });

    gridViewAction_ = new QAction(themeIcon("view-list-icons", QStyle::SP_FileDialogListView),
                                  tr("Grid View"), viewGroup);
    gridViewAction_->setCheckable(true);
    gridViewAction_->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_2));
    connect(gridViewAction_, &QAction::triggered, this, [this] { setViewMode(ViewMode::Grid); });

    hiddenAction_ = new QAction(themeIcon("view-hidden", QStyle::SP_FileDialogContentsView),
                                tr("Show Hidden Files"), this);
    hiddenAction_->setCheckable(true);
    hiddenAction_->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_H));
    connect(hiddenAction_, &QAction::toggled, this, &FileManagerWindow::setShowHidden);

    darkThemeAction_ = new QAction(themeIcon("weather-clear-night", QStyle::SP_DesktopIcon),
                                   tr("Dark Theme"), this);
    darkThemeAction_->setCheckable(true);
    darkThemeAction_->setShortcut(QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_D));
    connect(darkThemeAction_, &QAction::toggled, this, [this](bool dark) {
        setTheme(dark ? ThemeManager::Theme::Dark : ThemeManager::Theme::Light);
    });

    focusAddressAction_ = new QAction(tr("Edit Location"), this);
    focusAddressAction_->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_L));
    connect(focusAddressAction_, &QAction::triggered, this, [this] {
        addressBar_->setFocus();
        addressBar_->selectAll();
    });

    focusSearchAction_ = new QAction(themeIcon("edit-find", QStyle::SP_FileDialogContentsView),
                                     tr("Search"), this);
    focusSearchAction_->setShortcut(QKeySequence::Find);
    connect(focusSearchAction_, &QAction::triggered, this, [this] {
        searchBar_->setFocus();
        searchBar_->selectAll();
    });

    quitAction_ = new QAction(themeIcon("application-exit", QStyle::SP_DialogCloseButton), tr("Quit"), this);
    quitAction_->setShortcut(QKeySequence::Quit);
    connect(quitAction_, &QAction::triggered, this, &QWidget::close);
}

void FileManagerWindow::createMenus() {
    QMenu* file = menuBar()->addMenu(tr("&File"));
    file->addAction(newFolderAction_);
    file->addAction(newFileAction_);
    file->addSeparator();
    file->addAction(openAction_);
    file->addAction(revealAction_);
    file->addAction(renameAction_);
    file->addAction(propertiesAction_);
    file->addSeparator();
    file->addAction(trashAction_);
    file->addAction(deleteAction_);
    file->addSeparator();
    file->addAction(quitAction_);

    QMenu* edit = menuBar()->addMenu(tr("&Edit"));
    edit->addAction(cutAction_);
    edit->addAction(copyAction_);
    edit->addAction(pasteAction_);
    edit->addSeparator();
    edit->addAction(selectAllAction_);
    edit->addSeparator();
    edit->addAction(focusSearchAction_);
    edit->addAction(recursiveSearchAction_);

    QMenu* view = menuBar()->addMenu(tr("&View"));
    view->addAction(listViewAction_);
    view->addAction(gridViewAction_);
    view->addSeparator();
    view->addAction(hiddenAction_);
    view->addAction(darkThemeAction_);
    view->addSeparator();
    view->addAction(refreshAction_);

    QMenu* go = menuBar()->addMenu(tr("&Go"));
    go->addAction(backAction_);
    go->addAction(forwardAction_);
    go->addAction(upAction_);
    go->addAction(homeAction_);
    go->addSeparator();
    go->addAction(focusAddressAction_);
    go->addAction(addFavouriteAction_);
}

void FileManagerWindow::createToolBar() {
    auto* bar = addToolBar(tr("Navigation"));
    bar->setObjectName(QStringLiteral("navigationBar"));
    bar->setMovable(false);
    bar->setIconSize(QSize(20, 20));
    bar->setContextMenuPolicy(Qt::PreventContextMenu);

    bar->addAction(backAction_);
    bar->addAction(forwardAction_);
    bar->addAction(upAction_);
    bar->addAction(homeAction_);
    bar->addAction(refreshAction_);

    addressBar_ = new QLineEdit(bar);
    addressBar_->setObjectName(QStringLiteral("addressBar"));
    addressBar_->setPlaceholderText(tr("Location"));
    addressBar_->setClearButtonEnabled(false);
    connect(addressBar_, &QLineEdit::returnPressed, this, [this] {
        if (navigateToText(addressBar_->text())) {
            views_->currentWidget()->setFocus();
        } else {
            addressBar_->setText(addressText());
        }
    });
    bar->addWidget(addressBar_);

    searchBar_ = new QLineEdit(bar);
    searchBar_->setObjectName(QStringLiteral("searchBar"));
    searchBar_->setPlaceholderText(tr("Search  (name, *.glob, ext:cpp,hpp)"));
    searchBar_->setClearButtonEnabled(true);
    searchBar_->setFixedWidth(280);
    searchBar_->addAction(themeIcon("edit-find", QStyle::SP_FileDialogContentsView),
                          QLineEdit::LeadingPosition);
    connect(searchBar_, &QLineEdit::textChanged, this, &FileManagerWindow::onSearchTextChanged);
    connect(searchBar_, &QLineEdit::returnPressed, this,
            [this] { startSearch(searchBar_->text()); });
    auto* leave = new QAction(searchBar_);
    leave->setShortcut(QKeySequence(Qt::Key_Escape));
    leave->setShortcutContext(Qt::WidgetShortcut);
    connect(leave, &QAction::triggered, this, [this] {
        clearSearch();
        views_->currentWidget()->setFocus();
    });
    searchBar_->addAction(leave);
    bar->addWidget(searchBar_);

    bar->addSeparator();
    bar->addAction(listViewAction_);
    bar->addAction(gridViewAction_);
    bar->addAction(hiddenAction_);
    bar->addAction(darkThemeAction_);
}

void FileManagerWindow::createCentralWidget() {
    sidebar_ = new QListWidget(this);
    sidebar_->setObjectName(QStringLiteral("sidebar"));
    sidebar_->setIconSize(QSize(18, 18));
    sidebar_->setMinimumWidth(150);
    sidebar_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    connect(sidebar_, &QListWidget::itemClicked, this, &FileManagerWindow::onSidebarItemActivated);
    connect(sidebar_, &QListWidget::itemActivated, this, &FileManagerWindow::onSidebarItemActivated);
    sidebar_->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(sidebar_, &QWidget::customContextMenuRequested, this,
            &FileManagerWindow::showSidebarContextMenu);

    listView_ = new QTreeView(this);
    listView_->setModel(model_);
    listView_->setRootIsDecorated(false);
    listView_->setItemsExpandable(false);
    listView_->setUniformRowHeights(true); // lets Qt lay out large folders quickly
    listView_->setAllColumnsShowFocus(true);
    listView_->setSelectionMode(QAbstractItemView::ExtendedSelection);
    listView_->setSelectionBehavior(QAbstractItemView::SelectRows);
    listView_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    listView_->setIconSize(QSize(20, 20));
    listView_->setContextMenuPolicy(Qt::CustomContextMenu);
    listView_->header()->setStretchLastSection(false);
    listView_->header()->setSectionResizeMode(FileListModel::Name, QHeaderView::Stretch);
    listView_->header()->setSectionsMovable(false);
    listView_->header()->resizeSection(FileListModel::Size, 100);
    listView_->header()->resizeSection(FileListModel::Type, 140);
    listView_->header()->resizeSection(FileListModel::Modified, 170);

    gridView_ = new QListView(this);
    gridView_->setObjectName(QStringLiteral("grid"));
    gridView_->setModel(model_);
    gridView_->setModelColumn(FileListModel::Name);
    // One selection for both views: switching view keeps what is selected.
    gridView_->setSelectionModel(listView_->selectionModel());
    gridView_->setViewMode(QListView::IconMode);
    gridView_->setResizeMode(QListView::Adjust);
    gridView_->setMovement(QListView::Static);
    gridView_->setIconSize(QSize(48, 48));
    gridView_->setGridSize(QSize(132, 116)); // room for two lines of name
    gridView_->setSpacing(4);
    gridView_->setWordWrap(true);
    gridView_->setTextElideMode(Qt::ElideRight);
    gridView_->setSelectionMode(QAbstractItemView::ExtendedSelection);
    gridView_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    gridView_->setContextMenuPolicy(Qt::CustomContextMenu);

    for (QAbstractItemView* view : {static_cast<QAbstractItemView*>(listView_),
                                    static_cast<QAbstractItemView*>(gridView_)}) {
        connect(view, &QAbstractItemView::activated, this, &FileManagerWindow::activate);
        connect(view, &QWidget::customContextMenuRequested, this,
                &FileManagerWindow::showContextMenu);
    }
    connect(listView_->header(), &QHeaderView::sortIndicatorChanged, this,
            &FileManagerWindow::onSortIndicatorChanged);
    connect(listView_->selectionModel(), &QItemSelectionModel::selectionChanged, this,
            &FileManagerWindow::updateStatus);
    connect(listView_->selectionModel(), &QItemSelectionModel::selectionChanged, this,
            &FileManagerWindow::updateActionStates);
    connect(model_, &QAbstractItemModel::modelReset, this, &FileManagerWindow::updateActionStates);
    connect(model_, &QAbstractItemModel::modelReset, this, &FileManagerWindow::updateStatus);
    connect(model_, &QAbstractItemModel::rowsInserted, this, &FileManagerWindow::updateStatus);

    views_ = new QStackedWidget(this);
    views_->addWidget(listView_);
    views_->addWidget(gridView_);

    splitter_ = new QSplitter(Qt::Horizontal, this);
    splitter_->addWidget(sidebar_);
    splitter_->addWidget(views_);
    splitter_->setStretchFactor(0, 0);
    splitter_->setStretchFactor(1, 1);
    splitter_->setSizes({200, 900});
    splitter_->setChildrenCollapsible(false);
    setCentralWidget(splitter_);
}

void FileManagerWindow::createStatusBar() {
    statusLabel_ = new QLabel(this);
    statusBar()->addWidget(statusLabel_, 1);
    statusBar()->setSizeGripEnabled(false);

    progressLabel_ = new QLabel(this);
    progressBar_ = new QProgressBar(this);
    progressBar_->setFixedWidth(200);
    progressBar_->setTextVisible(false);
    cancelButton_ = new QToolButton(this);
    cancelButton_->setText(tr("Cancel"));
    cancelButton_->setToolTip(tr("Stop the running operation"));
    connect(cancelButton_, &QToolButton::clicked, this, [this] {
        pending_.clear();
        worker_->cancel();
    });
    for (QWidget* widget : {static_cast<QWidget*>(progressLabel_),
                            static_cast<QWidget*>(progressBar_),
                            static_cast<QWidget*>(cancelButton_)}) {
        statusBar()->addPermanentWidget(widget);
        widget->hide();
    }
}

void FileManagerWindow::populateSidebar() {
    sidebar_->clear();

    auto addHeader = [this](const QString& title) {
        auto* item = new QListWidgetItem(title.toUpper(), sidebar_);
        item->setFlags(Qt::NoItemFlags); // a label, not a destination
        QFont font = item->font();
        font.setPointSizeF(font.pointSizeF() * 0.85);
        font.setBold(true);
        item->setFont(font);
    };
    auto addPlace = [this](const QString& label, const fs::path& path, const char* icon,
                           QStyle::StandardPixmap fallback) {
        auto* item = new QListWidgetItem(themeIcon(icon, fallback), label, sidebar_);
        item->setData(kSidebarPathRole, toQString(path));
        item->setToolTip(toQString(path));
        return item;
    };

    addHeader(tr("Places"));
    const fs::path home = FileExplorer::homeDirectory();
    addPlace(tr("Home"), home, "user-home", QStyle::SP_DirHomeIcon);

    struct Standard {
        QStandardPaths::StandardLocation location;
        QString label;
        const char* icon;
    };
    const Standard standards[] = {
        {QStandardPaths::DesktopLocation, tr("Desktop"), "user-desktop"},
        {QStandardPaths::DocumentsLocation, tr("Documents"), "folder-documents"},
        {QStandardPaths::DownloadLocation, tr("Downloads"), "folder-download"},
        {QStandardPaths::MusicLocation, tr("Music"), "folder-music"},
        {QStandardPaths::PicturesLocation, tr("Pictures"), "folder-pictures"},
        {QStandardPaths::MoviesLocation, tr("Videos"), "folder-videos"},
    };
    std::set<fs::path> seen{home};
    for (const Standard& s : standards) {
        const QString location = QStandardPaths::writableLocation(s.location);
        if (location.isEmpty()) continue;
        const fs::path path = toPath(location);
        std::error_code ec;
        // Unconfigured locations fall back to the home directory; skip those.
        if (!fs::is_directory(path, ec) || !seen.insert(path).second) continue;
        addPlace(s.label, path, s.icon, QStyle::SP_DirIcon);
    }
    addPlace(tr("Trash"), trash_->filesDirectory(), "user-trash", QStyle::SP_TrashIcon);
    addPlace(tr("File System"), "/", "drive-harddisk", QStyle::SP_DriveHDIcon);

    const QStringList favourites = settings_->favourites();
    if (!favourites.isEmpty()) {
        addHeader(tr("Favourites"));
        for (const QString& favourite : favourites) {
            const fs::path path = toPath(favourite);
            addPlace(toQString(path.filename()), path, "folder-favorites", QStyle::SP_DirLinkIcon)
                ->setData(kSidebarFavouriteRole, true);
        }
    }
    highlightSidebar();
}

void FileManagerWindow::restoreSettings() {
    showHidden_ = settings_->showHidden();
    {
        const QSignalBlocker blocker(hiddenAction_);
        hiddenAction_->setChecked(showHidden_);
    }

    ListOptions options;
    options.sortKey = settings_->sortKey();
    options.ascending = settings_->sortAscending();
    model_->setSortOptions(options);
    int column = FileListModel::Name;
    switch (options.sortKey) {
    case SortKey::Size: column = FileListModel::Size; break;
    case SortKey::Type: column = FileListModel::Type; break;
    case SortKey::Modified: column = FileListModel::Modified; break;
    case SortKey::Name: break;
    }
    {
        // Set the indicator first so that enabling sorting does not trigger
        // a sort with Qt's default (descending on column 0).
        const QSignalBlocker blocker(listView_->header());
        listView_->header()->setSortIndicator(
            column, options.ascending ? Qt::AscendingOrder : Qt::DescendingOrder);
    }
    listView_->setSortingEnabled(true);

    setViewMode(settings_->viewMode());

    theme_ = ThemeManager::fromString(settings_->theme(), ThemeManager::systemDefault());
    {
        const QSignalBlocker blocker(darkThemeAction_);
        darkThemeAction_->setChecked(theme_ == ThemeManager::Theme::Dark);
    }

    const QByteArray geometry = settings_->windowGeometry();
    if (!geometry.isEmpty()) restoreGeometry(geometry);
    const QByteArray splitter = settings_->splitterState();
    if (!splitter.isEmpty()) splitter_->restoreState(splitter);
}

void FileManagerWindow::closeEvent(QCloseEvent* event) {
    if (isBusy() && !prompts_.confirm(tr("Operation in progress"),
                                      tr("A file operation is still running. Stop it and quit?"),
                                      true)) {
        event->ignore();
        return;
    }
    settings_->setWindowGeometry(saveGeometry());
    settings_->setSplitterState(splitter_->saveState());
    QMainWindow::closeEvent(event);
}

// --- navigation ------------------------------------------------------------

ListOptions FileManagerWindow::listOptions() const {
    ListOptions options = model_->sortOptions();
    options.showHidden = showHidden_;
    return options;
}

Result<bool> FileManagerWindow::load(const fs::path& path) {
    auto listing = explorer_->list(path, listOptions());
    if (!listing.ok()) return listing.error();
    showEntries(path, std::move(listing).value());
    return true;
}

void FileManagerWindow::showEntries(const fs::path& path, std::vector<FileEntry> entries) {
    current_ = path;
    mode_ = ContentMode::Folder;
    if (searchWorker_ != nullptr) searchWorker_->setCurrentGeneration(++searchGeneration_);
    folderEntries_ = entries;
    model_->setShowLocation(false);
    model_->setEntries(std::move(entries));

    addressBar_->setText(toQString(path));
    {
        const QSignalBlocker blocker(searchBar_);
        searchBar_->clear();
    }
    updateTitle();
    updateNavigationActions();
    highlightSidebar();
    updateStatus();
}

bool FileManagerWindow::navigateTo(const fs::path& path, bool addToHistory) {
    fs::path target = normalizedPath(path);

    // A file was given (address bar, command line): show its folder and
    // select the file.
    fs::path selectAfter;
    std::error_code ec;
    if (fs::is_regular_file(target, ec)) {
        selectAfter = target;
        target = target.parent_path();
    }

    const auto loaded = load(target);
    if (!loaded.ok()) {
        reportError(tr("Cannot open folder"), loaded.error());
        return false;
    }
    if (addToHistory) navigation_.navigateTo(target);
    updateNavigationActions();
    if (!selectAfter.empty()) selectPaths({selectAfter});
    return true;
}

bool FileManagerWindow::navigateToText(const QString& text) {
    const QString trimmed = text.trimmed();
    if (trimmed.isEmpty()) return false;

    fs::path path;
    if (trimmed == QLatin1String("~")) {
        path = FileExplorer::homeDirectory();
    } else if (trimmed.startsWith(QLatin1String("~/"))) {
        path = FileExplorer::homeDirectory() / toPath(trimmed.mid(2));
    } else {
        path = toPath(trimmed);
        if (path.is_relative()) path = current_ / path;
    }
    return navigateTo(path);
}

void FileManagerWindow::goBack() {
    const auto target = navigation_.back();
    if (!target) return;
    const auto loaded = load(*target);
    if (!loaded.ok()) {
        navigation_.forward(); // stay where we are, history unchanged
        reportError(tr("Cannot go back"), loaded.error());
    }
    updateNavigationActions();
}

void FileManagerWindow::goForward() {
    const auto target = navigation_.forward();
    if (!target) return;
    const auto loaded = load(*target);
    if (!loaded.ok()) {
        navigation_.back();
        reportError(tr("Cannot go forward"), loaded.error());
    }
    updateNavigationActions();
}

void FileManagerWindow::goUp() {
    if (current_.has_relative_path()) navigateTo(current_.parent_path());
}

void FileManagerWindow::goHome() { navigateTo(FileExplorer::homeDirectory()); }

void FileManagerWindow::refresh() {
    if (current_.empty()) return;
    if (mode_ == ContentMode::Results) {
        startSearch(searchBar_->text()); // results are refreshed by searching again
        return;
    }
    const std::vector<fs::path> selection = selectedPaths();
    const QString filter = mode_ == ContentMode::Filter ? searchBar_->text() : QString();

    // The folder may have been deleted or made unreadable behind our back:
    // fall back to the nearest ancestor that can still be shown.
    fs::path target = current_;
    for (;;) {
        const auto loaded = load(target);
        if (loaded.ok()) break;
        if (!target.has_relative_path()) {
            reportError(tr("Cannot refresh"), loaded.error());
            return;
        }
        target = target.parent_path();
    }
    if (target != navigation_.current()) {
        navigation_.navigateTo(target);
        updateNavigationActions();
        statusBar()->showMessage(tr("The folder is no longer available."), 5000);
    }
    if (!filter.isEmpty()) {
        {
            const QSignalBlocker blocker(searchBar_);
            searchBar_->setText(filter);
        }
        applyFilter(filter);
    }
    selectPaths(selection);
}

void FileManagerWindow::activate(const QModelIndex& index) {
    if (!index.isValid()) return;
    const FileEntry entry = model_->entryAt(index.row()); // copy: navigation resets the model
    if (entry.isDirectory()) {
        navigateTo(entry.path);
    } else {
        prompts_.openFile(entry.path);
    }
}

void FileManagerWindow::onSidebarItemActivated(QListWidgetItem* item) {
    if (item == nullptr) return;
    const QString stored = item->data(kSidebarPathRole).toString();
    if (stored.isEmpty()) return;
    const fs::path path = toPath(stored);
    if (path == trash_->filesDirectory()) {
        // The trash only exists once something was trashed.
        std::error_code ec;
        fs::create_directories(path, ec);
    }
    if (!navigateTo(path)) highlightSidebar();
}

void FileManagerWindow::highlightSidebar() {
    const QSignalBlocker blocker(sidebar_);
    sidebar_->setCurrentItem(nullptr);
    const QString here = toQString(current_);
    for (int row = 0; row < sidebar_->count(); ++row) {
        QListWidgetItem* item = sidebar_->item(row);
        if (!here.isEmpty() && item->data(kSidebarPathRole).toString() == here) {
            sidebar_->setCurrentItem(item);
            break;
        }
    }
}

void FileManagerWindow::updateNavigationActions() {
    backAction_->setEnabled(navigation_.canGoBack());
    forwardAction_->setEnabled(navigation_.canGoForward());
    upAction_->setEnabled(current_.has_relative_path());
}

// --- view state ------------------------------------------------------------

void FileManagerWindow::setShowHidden(bool show) {
    if (showHidden_ == show) return;
    showHidden_ = show;
    settings_->setShowHidden(show);
    {
        const QSignalBlocker blocker(hiddenAction_);
        hiddenAction_->setChecked(show);
    }
    refresh();
}

void FileManagerWindow::setViewMode(ViewMode mode) {
    viewMode_ = mode;
    views_->setCurrentWidget(mode == ViewMode::Grid ? static_cast<QWidget*>(gridView_)
                                                    : static_cast<QWidget*>(listView_));
    (mode == ViewMode::Grid ? gridViewAction_ : listViewAction_)->setChecked(true);
    settings_->setViewMode(mode);
}

void FileManagerWindow::setTheme(ThemeManager::Theme theme) {
    theme_ = theme;
    settings_->setTheme(ThemeManager::toString(theme));
    if (auto* app = qobject_cast<QApplication*>(QCoreApplication::instance())) {
        ThemeManager::apply(*app, theme);
    }
}

void FileManagerWindow::onSortIndicatorChanged() {
    // The view has already called model_->sort(); remember the choice.
    settings_->setSortKey(model_->sortOptions().sortKey);
    settings_->setSortAscending(model_->sortOptions().ascending);
}

// --- selection and status ---------------------------------------------------

std::vector<fs::path> FileManagerWindow::selectedPaths() const {
    // selectedRows() would miss the grid view, which selects one column only.
    std::set<int> rows;
    for (const QModelIndex& index : listView_->selectionModel()->selectedIndexes()) {
        rows.insert(index.row());
    }
    std::vector<fs::path> paths;
    paths.reserve(rows.size());
    for (const int row : rows) paths.push_back(model_->entryAt(row).path);
    return paths;
}

void FileManagerWindow::selectPaths(const std::vector<fs::path>& paths) {
    QItemSelection selection;
    QModelIndex first;
    for (const fs::path& path : paths) {
        const int row = model_->rowForPath(path);
        if (row < 0) continue;
        const QModelIndex left = model_->index(row, 0);
        selection.select(left, model_->index(row, FileListModel::ColumnCount - 1));
        if (!first.isValid()) first = left;
    }
    QItemSelectionModel* selectionModel = listView_->selectionModel();
    selectionModel->select(selection, QItemSelectionModel::ClearAndSelect);
    if (first.isValid()) {
        selectionModel->setCurrentIndex(first, QItemSelectionModel::NoUpdate);
        listView_->scrollTo(first);
        gridView_->scrollTo(first);
    }
}

void FileManagerWindow::updateStatus() {
    const std::vector<fs::path> selected = selectedPaths();
    if (selected.empty() && mode_ == ContentMode::Results) {
        statusLabel_->setText(searchStatus_);
        return;
    }
    if (!selected.empty()) {
        std::uintmax_t bytes = 0;
        bool anyFile = false;
        for (const fs::path& path : selected) {
            const FileEntry& entry = model_->entryAt(model_->rowForPath(path));
            if (!entry.isDirectory()) {
                bytes += entry.size;
                anyFile = true;
            }
        }
        QString text = tr("%1 selected").arg(counted(static_cast<int>(selected.size()), "item", "items"));
        if (anyFile) {
            text += QStringLiteral(" (%1)").arg(QString::fromStdString(FileMetadata::formatSize(bytes)));
        }
        statusLabel_->setText(text);
        return;
    }

    int folders = 0;
    int files = 0;
    for (const FileEntry& entry : model_->entries()) {
        (entry.isDirectory() ? folders : files) += 1;
    }
    QStringList parts;
    if (folders > 0) parts << counted(folders, "folder", "folders");
    if (files > 0) parts << counted(files, "file", "files");
    statusLabel_->setText(parts.isEmpty() ? tr("Empty folder") : parts.join(QStringLiteral(", ")));
}

QString FileManagerWindow::statusText() const { return statusLabel_->text(); }

QString FileManagerWindow::addressText() const { return toQString(current_); }

void FileManagerWindow::reportError(const QString& title, const Error& error) {
    prompts_.showError(title, describe(error));
}

} // namespace fm
