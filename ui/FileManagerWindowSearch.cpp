// Search and properties of FileManagerWindow: live filtering of the current
// folder, recursive background search, and the properties dialog.

#include "FileListModel.hpp"
#include "FileManagerWindow.hpp"
#include "PropertiesDialog.hpp"
#include "QtPath.hpp"

#include <QAction>
#include <QApplication>
#include <QHeaderView>
#include <QLineEdit>
#include <QStyle>
#include <QTreeView>

namespace fs = std::filesystem;

namespace fm {

QString countedNoun(int n, const char* singular, const char* plural); // FileManagerWindow.cpp

void FileManagerWindow::createSearchActions() {
    recursiveSearchAction_ = new QAction(tr("Search in Subfolders"), this);
    recursiveSearchAction_->setCheckable(true);
    recursiveSearchAction_->setChecked(true);

    revealAction_ = new QAction(QIcon::fromTheme(QStringLiteral("folder-open"),
                                                 style()->standardIcon(QStyle::SP_DirOpenIcon)),
                                tr("Open Containing Folder"), this);
    revealAction_->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_Return));
    connect(revealAction_, &QAction::triggered, this, &FileManagerWindow::revealSelection);

    propertiesAction_ =
        new QAction(QIcon::fromTheme(QStringLiteral("document-properties"),
                                     style()->standardIcon(QStyle::SP_FileDialogInfoView)),
                    tr("Properties"), this);
    propertiesAction_->setShortcut(QKeySequence(Qt::ALT | Qt::Key_Return));
    connect(propertiesAction_, &QAction::triggered, this, &FileManagerWindow::showProperties);
}

void FileManagerWindow::startSearchWorker() {
    searchWorker_ = new SearchWorker;
    searchWorker_->moveToThread(&searchThread_);
    connect(&searchThread_, &QThread::finished, searchWorker_, &QObject::deleteLater);
    connect(this, &FileManagerWindow::searchRequested, searchWorker_, &SearchWorker::start);
    connect(searchWorker_, &SearchWorker::matches, this, &FileManagerWindow::onSearchMatches);
    connect(searchWorker_, &SearchWorker::finished, this, &FileManagerWindow::onSearchFinished);
    connect(searchWorker_, &SearchWorker::failed, this, &FileManagerWindow::onSearchFailed);
    searchThread_.start();
}

void FileManagerWindow::updateTitle() {
    const QString name =
        current_.has_filename() ? toQString(current_.filename()) : toQString(current_);
    setWindowTitle(mode_ == ContentMode::Results ? tr("Search in %1 — File Manager").arg(name)
                                                 : tr("%1 — File Manager").arg(name));
}

void FileManagerWindow::setSearchText(const QString& text) { searchBar_->setText(text); }

void FileManagerWindow::onSearchTextChanged(const QString& text) {
    if (text.trimmed().isEmpty()) {
        if (mode_ != ContentMode::Folder) leaveSearch();
    } else {
        // Typing narrows the folder at once; Enter starts the real search.
        applyFilter(text);
    }
}

void FileManagerWindow::applyFilter(const QString& text) {
    searchWorker_->setCurrentGeneration(++searchGeneration_); // drop a running search
    mode_ = ContentMode::Filter;

    SearchQuery query = parseSearchText(text);
    query.includeHidden = true; // folderEntries_ already honours the hidden setting
    std::vector<FileEntry> shown = FileSearch::filter(folderEntries_, query);
    FileExplorer::sort(shown, model_->sortOptions());

    model_->setShowLocation(false);
    model_->setEntries(std::move(shown));
    updateTitle();
}

void FileManagerWindow::leaveSearch() {
    searchWorker_->setCurrentGeneration(++searchGeneration_);
    mode_ = ContentMode::Folder;
    std::vector<FileEntry> entries = folderEntries_;
    FileExplorer::sort(entries, model_->sortOptions());
    model_->setShowLocation(false);
    model_->setEntries(std::move(entries));
    updateTitle();
}

void FileManagerWindow::clearSearch() {
    if (searchBar_->text().isEmpty()) {
        if (mode_ != ContentMode::Folder) leaveSearch();
    } else {
        searchBar_->clear(); // textChanged does the rest
    }
}

void FileManagerWindow::startSearch(const QString& text) {
    if (text.trimmed().isEmpty() || current_.empty()) {
        clearSearch();
        return;
    }
    {
        const QSignalBlocker blocker(searchBar_);
        searchBar_->setText(text);
    }

    SearchQuery query = parseSearchText(text);
    query.root = current_;
    query.recursive = recursiveSearchAction_->isChecked();
    query.includeHidden = showHidden_;
    query.maxResults = kMaxSearchResults;

    mode_ = ContentMode::Results;
    searchStatus_ = tr("Searching…");
    model_->setShowLocation(true);
    model_->setEntries({});
    updateTitle();
    updateStatus();

    const quint64 generation = ++searchGeneration_;
    searchWorker_->setCurrentGeneration(generation);
    emit searchRequested(query, generation);
}

void FileManagerWindow::onSearchMatches(quint64 generation, const EntryBatch& entries) {
    if (generation != searchGeneration_ || mode_ != ContentMode::Results) return;
    model_->appendEntries(entries);
}

void FileManagerWindow::onSearchFinished(quint64 generation, const SearchStats& stats) {
    if (generation != searchGeneration_ || mode_ != ContentMode::Results) return;

    // Matches arrive in directory order; put them in the order the user chose.
    model_->sort(listView_->header()->sortIndicatorSection(),
                 listView_->header()->sortIndicatorOrder());

    QStringList parts;
    parts << (stats.matched == 0
                  ? tr("No results")
                  : countedNoun(static_cast<int>(stats.matched), "result", "results"));
    if (stats.truncated) parts << tr("only the first %1 are shown").arg(kMaxSearchResults);
    if (stats.unreadable > 0) {
        parts << tr("%1 could not be read")
                     .arg(countedNoun(static_cast<int>(stats.unreadable), "folder", "folders"));
    }
    searchStatus_ = parts.join(QStringLiteral(" — "));
    updateStatus();
    emit searchFinished();
}

void FileManagerWindow::onSearchFailed(quint64 generation, const QString& message) {
    if (generation != searchGeneration_ || mode_ != ContentMode::Results) return;
    prompts_.showError(tr("Search failed"), message);
    clearSearch();
    refresh(); // the folder may be gone; fall back to what can be shown
    emit searchFinished();
}

void FileManagerWindow::revealSelection() {
    const auto selected = selectedPaths();
    if (selected.size() != 1) return;
    const fs::path item = selected.front();
    if (navigateTo(item.parent_path())) selectPaths({item});
}

void FileManagerWindow::showProperties() {
    std::vector<fs::path> paths = selectedPaths();
    if (paths.empty()) {
        if (current_.empty()) return;
        paths.push_back(current_);
    }
    auto* dialog = new PropertiesDialog(std::move(paths), this);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->show(); // non-modal: browsing continues while sizes are computed
}

} // namespace fm
