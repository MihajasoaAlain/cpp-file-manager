// File operations of FileManagerWindow: actions, clipboard, the operation
// queue feeding the worker thread, and the context menus.

#include "FileListModel.hpp"
#include "FileManagerWindow.hpp"
#include "QtPath.hpp"
#include "core/PathUtils.hpp"

#include <QAction>
#include <QApplication>
#include <QClipboard>
#include <QInputDialog>
#include <QLabel>
#include <QListView>
#include <QListWidget>
#include <QMenu>
#include <QMessageBox>
#include <QMimeData>
#include <QProgressBar>
#include <QPushButton>
#include <QStatusBar>
#include <QStyle>
#include <QToolButton>
#include <QTreeView>
#include <QUrl>

#include <algorithm>

namespace fs = std::filesystem;

namespace fm {

namespace {

const int kSidebarPathRole = Qt::UserRole + 1;
const int kSidebarFavouriteRole = Qt::UserRole + 2;

/// Clipboard format shared by GNOME, Cinnamon, MATE and Xfce file managers:
/// "copy" or "cut" on the first line, then one URI per line.
const char kGnomeCopiedFiles[] = "x-special/gnome-copied-files";

QIcon themeIcon(const char* name, QStyle::StandardPixmap fallback) {
    return QIcon::fromTheme(QLatin1String(name), QApplication::style()->standardIcon(fallback));
}

std::string toNativeName(const QString& name) { return QFile::encodeName(name).toStdString(); }

QString quotedName(const fs::path& path) {
    return QStringLiteral("“%1”").arg(toQString(path.filename()));
}

/// "“name”" for one item, "N items" for several.
QString describeSelection(const std::vector<fs::path>& paths) {
    return paths.size() == 1 ? quotedName(paths.front())
                             : QObject::tr("%1 items").arg(paths.size());
}

QString operationLabel(OperationRequest::Kind kind) {
    switch (kind) {
    case OperationRequest::Kind::Copy: return QObject::tr("Copying");
    case OperationRequest::Kind::Move: return QObject::tr("Moving");
    case OperationRequest::Kind::Trash: return QObject::tr("Moving to trash");
    case OperationRequest::Kind::Delete: return QObject::tr("Deleting");
    }
    return {};
}

} // namespace

// --- set-up ----------------------------------------------------------------

void FileManagerWindow::createOperationActions() {
    prompts_.askText = [this](const QString& title, const QString& label,
                              const QString& initial) -> std::optional<QString> {
        bool accepted = false;
        const QString text =
            QInputDialog::getText(this, title, label, QLineEdit::Normal, initial, &accepted);
        if (!accepted) return std::nullopt;
        return text;
    };
    prompts_.askConflict = [this](const QString& description) -> std::optional<ConflictPolicy> {
        QMessageBox box(QMessageBox::Question, tr("Item already exists"), description,
                        QMessageBox::NoButton, this);
        QPushButton* keepBoth = box.addButton(tr("Keep Both"), QMessageBox::AcceptRole);
        QPushButton* replace = box.addButton(tr("Replace"), QMessageBox::DestructiveRole);
        QPushButton* skip = box.addButton(tr("Skip"), QMessageBox::RejectRole);
        box.setDefaultButton(keepBoth); // the answer that loses nothing
        box.setEscapeButton(skip);
        box.exec();
        if (box.clickedButton() == keepBoth) return ConflictPolicy::KeepBoth;
        if (box.clickedButton() == replace) return ConflictPolicy::Overwrite;
        return std::nullopt;
    };

    openAction_ = new QAction(themeIcon("document-open", QStyle::SP_DialogOpenButton), tr("Open"), this);
    connect(openAction_, &QAction::triggered, this, [this] {
        const auto selected = selectedPaths();
        if (!selected.empty()) activate(model_->index(model_->rowForPath(selected.front()), 0));
    });

    cutAction_ = new QAction(themeIcon("edit-cut", QStyle::SP_FileIcon), tr("Cut"), this);
    cutAction_->setShortcut(QKeySequence::Cut);
    connect(cutAction_, &QAction::triggered, this, &FileManagerWindow::cutSelection);

    copyAction_ = new QAction(themeIcon("edit-copy", QStyle::SP_FileIcon), tr("Copy"), this);
    copyAction_->setShortcut(QKeySequence::Copy);
    connect(copyAction_, &QAction::triggered, this, &FileManagerWindow::copySelection);

    pasteAction_ = new QAction(themeIcon("edit-paste", QStyle::SP_FileIcon), tr("Paste"), this);
    pasteAction_->setShortcut(QKeySequence::Paste);
    connect(pasteAction_, &QAction::triggered, this, &FileManagerWindow::paste);

    renameAction_ = new QAction(themeIcon("edit-rename", QStyle::SP_FileIcon), tr("Rename…"), this);
    renameAction_->setShortcut(QKeySequence(Qt::Key_F2));
    connect(renameAction_, &QAction::triggered, this, &FileManagerWindow::renameSelected);

    trashAction_ = new QAction(themeIcon("user-trash", QStyle::SP_TrashIcon), tr("Move to Trash"), this);
    trashAction_->setShortcut(QKeySequence(Qt::Key_Delete));
    connect(trashAction_, &QAction::triggered, this, &FileManagerWindow::trashSelection);

    deleteAction_ = new QAction(themeIcon("edit-delete", QStyle::SP_DialogDiscardButton),
                                tr("Delete Permanently…"), this);
    deleteAction_->setShortcut(QKeySequence(Qt::SHIFT | Qt::Key_Delete));
    connect(deleteAction_, &QAction::triggered, this,
            &FileManagerWindow::deleteSelectionPermanently);

    newFolderAction_ = new QAction(themeIcon("folder-new", QStyle::SP_FileDialogNewFolder),
                                   tr("New Folder…"), this);
    newFolderAction_->setShortcut(QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_N));
    connect(newFolderAction_, &QAction::triggered, this, &FileManagerWindow::newFolder);

    newFileAction_ = new QAction(themeIcon("document-new", QStyle::SP_FileIcon), tr("New File…"), this);
    newFileAction_->setShortcut(QKeySequence::New);
    connect(newFileAction_, &QAction::triggered, this, &FileManagerWindow::newFile);

    selectAllAction_ = new QAction(themeIcon("edit-select-all", QStyle::SP_FileIcon), tr("Select All"), this);
    selectAllAction_->setShortcut(QKeySequence::SelectAll);
    connect(selectAllAction_, &QAction::triggered, this, [this] { listView_->selectAll(); });

    addFavouriteAction_ = new QAction(themeIcon("bookmark-new", QStyle::SP_DirLinkIcon),
                                      tr("Add to Favourites"), this);
    addFavouriteAction_->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_D));
    connect(addFavouriteAction_, &QAction::triggered, this, [this] {
        const auto selected = selectedPaths();
        std::error_code ec;
        const bool oneFolder = selected.size() == 1 && fs::is_directory(selected.front(), ec);
        addFavourite(oneFolder ? selected.front() : current_);
    });

    connect(QGuiApplication::clipboard(), &QClipboard::dataChanged, this,
            &FileManagerWindow::updateActionStates);
}

void FileManagerWindow::startWorker() {
    worker_ = new FileOperationWorker(operations_, trash_);
    worker_->moveToThread(&workerThread_);
    connect(&workerThread_, &QThread::finished, worker_, &QObject::deleteLater);
    // Different threads: these connections are queued, so run() executes on
    // the worker thread and the two slots below on the GUI thread.
    connect(this, &FileManagerWindow::operationRequested, worker_, &FileOperationWorker::run);
    connect(worker_, &FileOperationWorker::progress, this, &FileManagerWindow::onOperationProgress);
    connect(worker_, &FileOperationWorker::finished, this, &FileManagerWindow::onOperationFinished);
    workerThread_.start();
}

void FileManagerWindow::updateActionStates() {
    const auto selected = selectedPaths();
    const bool any = !selected.empty();
    openAction_->setEnabled(any);
    cutAction_->setEnabled(any);
    copyAction_->setEnabled(any);
    trashAction_->setEnabled(any);
    deleteAction_->setEnabled(any);
    renameAction_->setEnabled(selected.size() == 1);
    revealAction_->setEnabled(selected.size() == 1);
    pasteAction_->setEnabled(canPaste());
}

// --- create and rename -----------------------------------------------------

bool FileManagerWindow::createFolder(const QString& name) {
    const auto created = operations_->createDirectory(current_, toNativeName(name));
    if (!created.ok()) {
        reportError(tr("Cannot create folder"), created.error());
        return false;
    }
    refresh();
    selectPaths({created.value()});
    return true;
}

bool FileManagerWindow::createFile(const QString& name) {
    const auto created = operations_->createFile(current_, toNativeName(name));
    if (!created.ok()) {
        reportError(tr("Cannot create file"), created.error());
        return false;
    }
    refresh();
    selectPaths({created.value()});
    return true;
}

bool FileManagerWindow::renamePath(const fs::path& path, const QString& newName) {
    const auto renamed = operations_->rename(path, toNativeName(newName));
    if (!renamed.ok()) {
        reportError(tr("Cannot rename"), renamed.error());
        return false;
    }
    refresh();
    selectPaths({renamed.value()});
    return true;
}

void FileManagerWindow::newFolder() {
    const auto name = prompts_.askText(tr("New Folder"), tr("Folder name:"), tr("New Folder"));
    if (name && !name->isEmpty()) createFolder(*name);
}

void FileManagerWindow::newFile() {
    const auto name = prompts_.askText(tr("New File"), tr("File name:"), tr("New File.txt"));
    if (name && !name->isEmpty()) createFile(*name);
}

void FileManagerWindow::renameSelected() {
    const auto selected = selectedPaths();
    if (selected.size() != 1) return;
    const QString current = toQString(selected.front().filename());
    const auto name = prompts_.askText(tr("Rename"), tr("New name:"), current);
    if (name && !name->isEmpty() && *name != current) renamePath(selected.front(), *name);
}

// --- clipboard -------------------------------------------------------------

void FileManagerWindow::setClipboard(const std::vector<fs::path>& paths, bool cut) {
    if (paths.empty()) return;
    QList<QUrl> urls;
    QByteArray gnome = cut ? "cut" : "copy";
    for (const fs::path& path : paths) {
        const QUrl url = QUrl::fromLocalFile(toQString(path));
        urls.append(url);
        gnome += '\n' + url.toEncoded();
    }
    auto* mime = new QMimeData; // owned by the clipboard from here on
    mime->setUrls(urls);
    mime->setData(QLatin1String(kGnomeCopiedFiles), gnome);
    QGuiApplication::clipboard()->setMimeData(mime);
    statusBar()->showMessage(cut ? tr("%1 ready to move").arg(describeSelection(paths))
                                 : tr("%1 copied").arg(describeSelection(paths)),
                             3000);
}

void FileManagerWindow::copySelection() { setClipboard(selectedPaths(), false); }

void FileManagerWindow::cutSelection() { setClipboard(selectedPaths(), true); }

bool FileManagerWindow::canPaste() const {
    const QMimeData* mime = QGuiApplication::clipboard()->mimeData();
    if (mime == nullptr || !mime->hasUrls() || current_.empty()) return false;
    const QList<QUrl> urls = mime->urls();
    return std::any_of(urls.begin(), urls.end(), [](const QUrl& url) { return url.isLocalFile(); });
}

void FileManagerWindow::paste() {
    if (!canPaste()) return;
    const QMimeData* mime = QGuiApplication::clipboard()->mimeData();

    OperationRequest request;
    request.destination = current_;
    for (const QUrl& url : mime->urls()) {
        if (url.isLocalFile()) request.sources.push_back(toPath(url.toLocalFile()));
    }
    const bool cut = mime->data(QLatin1String(kGnomeCopiedFiles)).startsWith("cut");
    request.kind = cut ? OperationRequest::Kind::Move : OperationRequest::Kind::Copy;

    // Pasting a copy into the folder it came from is a "duplicate": there is
    // nothing to ask, the copy simply gets a numbered name.
    const bool inPlace = std::all_of(request.sources.begin(), request.sources.end(),
                                     [this](const fs::path& source) {
                                         return normalizedPath(source).parent_path() == current_;
                                     });
    if (!cut && inPlace) request.conflict = ConflictPolicy::KeepBoth;

    if (cut) QGuiApplication::clipboard()->clear(); // a cut is pasted once
    enqueue(std::move(request));
}

// --- delete ----------------------------------------------------------------

void FileManagerWindow::trashSelection() {
    const auto selected = selectedPaths();
    if (selected.empty()) return;

    const bool trashable = std::all_of(selected.begin(), selected.end(),
                                       [this](const fs::path& p) { return trash_->canTrash(p); });
    if (!trashable) {
        // Trashing is a rename and cannot cross filesystems. Offer the only
        // alternative explicitly rather than deleting silently.
        if (prompts_.confirm(tr("Cannot move to trash"),
                             tr("%1 cannot be moved to the trash because it is on a different "
                                "filesystem.\n\nDelete permanently instead? This cannot be undone.")
                                 .arg(describeSelection(selected)),
                             true)) {
            enqueue({OperationRequest::Kind::Delete, selected, {}, ConflictPolicy::Fail});
        }
        return;
    }

    if (!prompts_.confirm(tr("Move to Trash"),
                          tr("Move %1 to the trash?").arg(describeSelection(selected)), false)) {
        return;
    }
    enqueue({OperationRequest::Kind::Trash, selected, {}, ConflictPolicy::Fail});
}

void FileManagerWindow::deleteSelectionPermanently() {
    const auto selected = selectedPaths();
    if (selected.empty()) return;
    if (!prompts_.confirm(tr("Delete Permanently"),
                          tr("Permanently delete %1?\n\nThis cannot be undone.")
                              .arg(describeSelection(selected)),
                          true)) {
        return;
    }
    enqueue({OperationRequest::Kind::Delete, selected, {}, ConflictPolicy::Fail});
}

// --- the operation queue -----------------------------------------------------

void FileManagerWindow::enqueue(OperationRequest request, bool atFront) {
    if (request.sources.empty()) return;
    if (atFront) {
        pending_.push_front(std::move(request));
    } else {
        pending_.push_back(std::move(request));
    }
    startNextOperation();
}

void FileManagerWindow::startNextOperation() {
    if (busy_ || pending_.empty()) return;
    const OperationRequest request = std::move(pending_.front());
    pending_.pop_front();
    busy_ = true;

    progressLabel_->setText(operationLabel(request.kind) + QStringLiteral("…"));
    progressBar_->setRange(0, 0); // busy indicator until the first progress report
    progressLabel_->show();
    progressBar_->show();
    cancelButton_->show();
    emit operationRequested(request);
}

void FileManagerWindow::onOperationProgress(quint64 bytesDone, quint64 bytesTotal, int itemsDone,
                                            int itemsTotal, const QString& currentItem) {
    if (!busy_) return;
    // Bytes describe a copy best; operations without data fall back to items.
    if (bytesTotal > 0) {
        progressBar_->setRange(0, 1000);
        progressBar_->setValue(static_cast<int>(bytesDone * 1000 / bytesTotal));
    } else if (itemsTotal > 0) {
        progressBar_->setRange(0, itemsTotal);
        progressBar_->setValue(itemsDone);
    }
    progressBar_->setToolTip(tr("%1 of %2 items — %3").arg(itemsDone).arg(itemsTotal).arg(currentItem));
}

void FileManagerWindow::onOperationFinished(const OperationRequest& request,
                                            const OperationReport& report) {
    busy_ = false;
    progressLabel_->hide();
    progressBar_->hide();
    cancelButton_->hide();

    // Sources whose destination name was taken can be retried with a policy
    // chosen by the user. Only the first attempt asks, so a refusal by the
    // engine on the retry is reported as an ordinary error.
    std::vector<fs::path> conflicting;
    std::vector<const Error*> failures;
    const bool mayAsk = request.conflict == ConflictPolicy::Fail &&
                        (request.kind == OperationRequest::Kind::Copy ||
                         request.kind == OperationRequest::Kind::Move);
    for (const Error& error : report.errors) {
        const auto source =
            std::find_if(request.sources.begin(), request.sources.end(), [&](const fs::path& s) {
                return request.destination / normalizedPath(s).filename() == error.path;
            });
        if (mayAsk && error.code == ErrorCode::AlreadyExists && source != request.sources.end()) {
            conflicting.push_back(*source);
        } else {
            failures.push_back(&error);
        }
    }

    if (!conflicting.empty()) {
        const QString description =
            tr("%1 already exists in “%2”.")
                .arg(conflicting.size() == 1 ? quotedName(conflicting.front())
                                             : tr("%1 items").arg(conflicting.size()),
                     toQString(request.destination.filename()));
        if (const auto policy = prompts_.askConflict(description)) {
            enqueue({request.kind, conflicting, request.destination, *policy}, true);
        }
    }

    if (!failures.empty()) {
        constexpr std::size_t kShown = 8;
        QStringList lines;
        for (std::size_t i = 0; i < failures.size() && i < kShown; ++i) {
            lines << QStringLiteral("%1: %2").arg(toQString(failures[i]->path),
                                                  QString::fromStdString(failures[i]->message));
        }
        if (failures.size() > kShown) lines << tr("… and %1 more").arg(failures.size() - kShown);
        prompts_.showError(tr("Some items could not be processed"), lines.join(QLatin1Char('\n')));
    }
    if (report.cancelled) statusBar()->showMessage(tr("Operation cancelled."), 4000);

    refresh();
    startNextOperation();
    if (!isBusy()) emit operationsIdle();
}

// --- favourites ------------------------------------------------------------

QStringList FileManagerWindow::favourites() const { return settings_->favourites(); }

void FileManagerWindow::addFavourite(const fs::path& folder) {
    QStringList list = settings_->favourites();
    const QString entry = toQString(folder);
    if (entry.isEmpty() || list.contains(entry)) return;
    list.append(entry);
    settings_->setFavourites(list);
    populateSidebar();
}

void FileManagerWindow::removeFavourite(const fs::path& folder) {
    QStringList list = settings_->favourites();
    if (list.removeAll(toQString(folder)) == 0) return;
    settings_->setFavourites(list);
    populateSidebar();
}

// --- context menus -----------------------------------------------------------

void FileManagerWindow::showContextMenu(const QPoint& position) {
    auto* view = qobject_cast<QAbstractItemView*>(sender());
    if (view == nullptr) return;

    const QModelIndex index = view->indexAt(position);
    QItemSelectionModel* selection = listView_->selectionModel();
    if (!index.isValid()) {
        selection->clearSelection();
    } else if (!selection->isSelected(index)) {
        // Right-clicking outside the selection acts on the clicked item.
        selection->select(index, QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows);
        selection->setCurrentIndex(index, QItemSelectionModel::NoUpdate);
    }

    QMenu menu(this);
    if (index.isValid()) {
        menu.addAction(openAction_);
        if (mode_ == ContentMode::Results) menu.addAction(revealAction_);
        menu.addSeparator();
        menu.addAction(cutAction_);
        menu.addAction(copyAction_);
        menu.addAction(pasteAction_);
        menu.addSeparator();
        menu.addAction(renameAction_);
        menu.addAction(trashAction_);
        menu.addAction(deleteAction_);
        if (selectedPaths().size() == 1 && model_->entryAt(index.row()).isDirectory()) {
            menu.addSeparator();
            menu.addAction(addFavouriteAction_);
        }
        menu.addSeparator();
        menu.addAction(propertiesAction_);
    } else {
        menu.addAction(newFolderAction_);
        menu.addAction(newFileAction_);
        menu.addSeparator();
        menu.addAction(pasteAction_);
        menu.addAction(selectAllAction_);
        menu.addSeparator();
        menu.addAction(refreshAction_);
        menu.addAction(addFavouriteAction_);
        menu.addAction(propertiesAction_);
    }
    menu.exec(view->viewport()->mapToGlobal(position));
}

void FileManagerWindow::showSidebarContextMenu(const QPoint& position) {
    QListWidgetItem* item = sidebar_->itemAt(position);
    if (item == nullptr || !item->data(kSidebarFavouriteRole).toBool()) return;

    QMenu menu(this);
    QAction* remove = menu.addAction(themeIcon("list-remove", QStyle::SP_DialogCloseButton),
                                     tr("Remove from Favourites"));
    if (menu.exec(sidebar_->viewport()->mapToGlobal(position)) == remove) {
        removeFavourite(toPath(item->data(kSidebarPathRole).toString()));
    }
}

} // namespace fm
