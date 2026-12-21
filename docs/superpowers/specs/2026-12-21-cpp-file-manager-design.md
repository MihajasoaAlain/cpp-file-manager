# C++ File Manager — Design

Date: 2026-12-21. Status: approved.

## Intent

A modern Linux file manager written in C++ with Qt 6 Widgets, built to be
shown in a C++ developer's GitHub portfolio. The code has to read as
professional work: a clean split between engine and UI, tests on the critical
operations, sanitizer-clean, and documented.

## Goals

- Browse directories, with back/forward/up/home, hidden files, sorting by
  name, size, type and date, and refresh.
- Create, rename, copy, move and delete files and folders, including
  multi-selection, with confirmation before every deletion.
- Search by name and extension, recursively, with result filtering.
- Properties dialog: name, full path, size, type, timestamps, Linux
  permissions, owner and group, symlink target.
- Long operations run off the UI thread with a progress bar and cancel.
- UI: favourites sidebar, navigation toolbar, address bar, list and grid
  views, search bar, context menu, status bar with counts, dark and light
  themes, keyboard shortcuts.
- Builds with CMake on Arch Linux and other current distributions.
- GoogleTest unit tests; ASan and UBSan build option.

## Non-goals

- Network filesystems, archives, thumbnails, tabs, drag and drop between
  applications, mounting drives, a plugin system.
- Windows or macOS support.

## Anti-goals

- Business logic inside widget classes.
- Shelling out (`system`, `popen`, `QProcess` with `rm`/`cp`) to manipulate
  files.
- Deleting anything without an explicit confirmation.

## Constraints

- C++20, Qt 6 Widgets, `std::filesystem`, CMake, GoogleTest.
- Developed phase by phase; each phase builds and passes its tests before the
  next begins.

## Approaches

1. **Qt-free core library plus Qt application (chosen).** `fm_core` is a
   static library in pure C++20. The Qt layer adapts it to models, widgets and
   a worker thread. The engine is testable without a display and the boundary
   is enforced by the linker. Cost: a thin adapter layer and conversions
   between `std::filesystem::path` and `QString`.
2. **All-Qt, built on `QFileSystemModel` and `QFile`.** Less code, but the
   requested classes (`FileExplorer`, `FileOperations`, ...) would be thin
   wrappers, the spec asks for `std::filesystem`, and tests would need a
   `QApplication`.
3. **Core as a separate process or service.** Far more than the project
   needs.

## Architecture

```
fm_core (static, no Qt)                 fm_app (Qt 6 Widgets)
  core/FileEntry, Error, Result           FileManagerWindow
  core/FileExplorer   (IFileExplorer)     FileListModel (QAbstractTableModel)
  core/FileMetadata                       FileOperationWorker (QObject on QThread)
  operations/FileOperations               SearchWorker
     (IFileOperations)                    PropertiesDialog
  operations/Trash                        ThemeManager (QSS, dark and light)
  search/FileSearch                       Settings (QSettings wrapper)
  navigation/NavigationManager
```

- **Errors.** Core functions do not throw. They use the `std::error_code`
  overloads of `std::filesystem` and return `Result<T>` (value or `Error`
  with a code, the path and a message). Permission failures become messages
  in the UI.
- **Operations.** `FileOperations` takes a progress callback and a
  cancellation token (`std::atomic<bool>`). Files are copied in chunks
  (1 MiB) so progress and cancel work on large files. A move tries `rename`
  first and falls back to copy-then-remove across filesystems. Symlinks are
  copied as links, never followed, during recursive copy and delete. Copying
  a directory into itself is rejected. Name conflicts are reported; the UI
  asks to skip, overwrite or keep both.
- **Delete.** Default is a move to the freedesktop.org Trash
  (`$XDG_DATA_HOME/Trash` with `.trashinfo` files). Shift+Delete deletes
  permanently. Both ask for confirmation. Deleting `/` or the home directory
  is refused in the core. Trash on other mount points is out of scope: there
  the UI offers permanent deletion instead.
- **Search.** `FileSearch` walks with `recursive_directory_iterator`,
  skipping directories it cannot read, matching a case-insensitive name
  substring or glob, an optional extension list, and optional hidden files.
  It streams matches through a callback and honours the cancellation token.
- **Navigation.** `NavigationManager` holds back and forward stacks, with no
  filesystem access, so it is trivially testable.
- **Threading.** `FileOperationWorker` and `SearchWorker` live on a `QThread`
  and talk to the window through queued signals. Directory listing is
  synchronous; it is fast enough for ordinary directories and is noted as a
  limitation for very large ones.
- **Settings.** `QSettings` stores theme, view mode, hidden-files toggle,
  sort order, window geometry and favourites. No SQLite: nothing here needs
  queries.

## Layout

The tree from the brief, with `ui/` holding `FileManagerWindow` and the other
Qt classes, `ui/resources/` holding the QSS themes and icons, and `tests/`
holding one test file per core class.

## Calls made by the builder, not the user

- Trash by default, with Shift+Delete for permanent deletion.
- No SQLite.
- `FileManagerWindow` rather than `MainWindow` as the window class name.
- Extra tests beyond the three named: `NavigationManagerTest`,
  `FileMetadataTest`, `TrashTest`.
- Icons come from the system icon theme (`QIcon::fromTheme`) with
  `QFileIconProvider` as fallback.

## Left to the builder

Exact widget layout and styling, the shortcut list, naming of private
helpers, README wording.
