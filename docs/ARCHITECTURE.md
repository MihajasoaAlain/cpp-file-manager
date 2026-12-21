# Architecture

## Overview

```
┌──────────────────────────────────────────────────────────────────────┐
│ cpp-file-manager (executable)                                        │
│   src/main.cpp — composition root: creates the engine objects and    │
│   hands them to the window as interfaces                             │
└──────────────────────────────────────────────────────────────────────┘
                 │
┌──────────────────────────────────────────────────────────────────────┐
│ fm_ui (static library, Qt 6 Widgets)                                 │
│                                                                      │
│   FileManagerWindow ── FileListModel ── IconProvider                 │
│        │        │                                                    │
│        │        ├── FileOperationWorker   (worker thread)            │
│        │        ├── SearchWorker          (search thread)            │
│        │        └── PropertiesDialog      (thread pool task)         │
│        └── Settings, ThemeManager                                    │
└──────────────────────────────────────────────────────────────────────┘
                 │  IFileExplorer, IFileOperations, Trash, FileSearch
┌──────────────────────────────────────────────────────────────────────┐
│ fm_core (static library, C++20, no Qt)                               │
│                                                                      │
│   core/        Error, Result<T>, FileEntry, FileExplorer,            │
│                FileMetadata, PathUtils                               │
│   operations/  FileOperations, Trash                                 │
│   search/      FileSearch                                            │
│   navigation/  NavigationManager                                     │
└──────────────────────────────────────────────────────────────────────┘
```

Dependencies point downwards only. `fm_core` is linked without Qt, so a Qt
include in the engine does not compile: the boundary is enforced by the
build, not by convention.

## Responsibilities

| Class | Responsibility |
| --- | --- |
| `FileExplorer` | List one directory, filtered and sorted. |
| `FileMetadata` | Read the properties of one item; format sizes and permissions; measure a tree. |
| `FileOperations` | Create, rename, copy, move, delete. Reports progress, honours cancellation. |
| `Trash` | Move items to a freedesktop.org trash directory. |
| `FileSearch` | Walk a tree and report matches; filter entries already in memory. |
| `NavigationManager` | Back and forward history. No filesystem access. |
| `FileListModel` | Present `FileEntry` values to Qt's views. Formatting only. |
| `FileOperationWorker` | Run one operation request on the worker thread, throttle progress signals. |
| `SearchWorker` | Run a search on its own thread, batch results, drop superseded searches. |
| `FileManagerWindow` | Widgets, actions, and turning gestures into engine calls. |
| `PropertiesDialog` | Show `FileProperties`; compute folder sizes off the GUI thread. |
| `Settings` | Typed preferences over `QSettings`. |
| `ThemeManager` | Palette and style sheet for the light and dark themes. |

`FileManagerWindow` is split over three source files (`FileManagerWindow.cpp`
for browsing, `…Operations.cpp` for file operations, `…Search.cpp` for search
and properties) so that each file covers one concern.

## Design decisions

### A Qt-free engine

The alternative was to build on `QFileSystemModel` and `QFile`. That is less
code, but it ties the logic to the widget toolkit and makes every test need a
`QApplication`. With the engine separate, 152 of the tests are plain
GoogleTest binaries that run in milliseconds, and the engine could be reused
behind a command-line tool or a different interface.

### Errors are values

Engine functions do not throw. They return `Result<T>` (a value or an
`Error`) or, for operations over many items, an `OperationReport` listing
every failure.

- A missing file or a denied permission is an expected outcome for a file
  manager, not an exceptional one.
- Operations run on a worker thread. A value crosses a thread boundary in a
  signal; an exception does not.
- One failing item must not abort the other ninety-nine. A report can say
  "97 copied, 3 failed, here is why"; an exception cannot.

`Error` carries a coarse `ErrorCode` for the UI to branch on, the path
concerned, and the system's message.

### Interfaces where they buy something

`IFileExplorer` and `IFileOperations` exist because the window and the worker
depend on them and can be given fakes. `FileSearch`, `FileMetadata` and
`NavigationManager` have no interface: they are stateless or trivially
constructible, and an interface would only add indirection.

### Copying

- **Chunked** in 1 MiB blocks with `read`/`write`. Each block is a progress
  report and a cancellation checkpoint, so a 10 GiB file is as responsive to
  Cancel as a thousand small ones.
- **Atomic per file.** Data goes to a temporary file beside the destination
  and is renamed into place when complete. A cancelled or failed copy leaves
  nothing behind, and an overwrite keeps the old file until the new one is
  whole.
- **Symlinks are copied as links** and never followed. This is what makes a
  tree containing a link to its own parent safe to copy or delete.
- **A directory cannot be copied or moved into itself.** Both paths are
  canonicalised first, so the check also holds through symlinks.
- **Move** is `rename(2)` when possible. Across filesystems it falls back to
  copy-then-delete, and deletes the source only if the copy was complete.
- **Conflicts** are decided by a `ConflictPolicy` per call. The UI first runs
  with `Fail`; if the report contains conflicts it asks once and re-runs just
  those items with the chosen policy. The engine never prompts.

### Deleting

Two different operations, both confirmed by the UI:

- **Trash** follows the freedesktop.org specification: the item is renamed
  into `$XDG_DATA_HOME/Trash/files` and described by a `.trashinfo` file. The
  info file is created with `O_EXCL` first, which reserves the name
  atomically as the specification requires.
- **Permanent delete** walks the tree with `lstat`, unlinking as it goes.

`FileOperations::isProtectedPath` refuses `/`, its direct children and the
home directory. The check lives in the engine so that no caller can skip it.

### Threads

| Thread | Runs | Talks to the GUI through |
| --- | --- | --- |
| GUI | widgets, directory listing | — |
| worker | `FileOperationWorker::run` | queued signals `progress`, `finished` |
| search | `SearchWorker::start` | queued signals `matches`, `finished`, `failed` |
| pool | folder size for `PropertiesDialog` | `QFutureWatcher` |

Rules that keep this simple:

- Workers share no mutable state with the GUI. Requests and reports are
  copied into signals.
- The only cross-thread calls are `cancel()` and `setCurrentGeneration()`,
  which write atomics.
- Copy and search have separate threads so that neither waits for the other.
- Operations are queued and run one at a time; two concurrent copies to the
  same disk are slower than two sequential ones and much harder to report on.
- Every search has a generation number. Starting a new search or leaving the
  results bumps it, which interrupts the old search and makes the window
  ignore anything it still delivers.
- Progress signals are throttled to one per 50 ms. Without that, copying many
  small files floods the event loop.

### Sorting and filtering in the engine

`FileListModel::sort` delegates to `FileExplorer::sort`, and the live filter
uses `FileSearch::filter`. A `QSortFilterProxyModel` would have duplicated
both rules in the UI, where they could not be tested without widgets and
could drift from what search does.

### Preferences without a database

Theme, view mode, sort order, favourites and window geometry are a handful of
independent keys. `QSettings` stores them in an INI file under `~/.config`.
SQLite would add a dependency and a schema for no query that needs one.

### Testable dialogs

Modal dialogs block, which makes them untestable. The window asks its
questions through a `UserPrompts` struct of `std::function`s; the defaults
show `QMessageBox`/`QInputDialog`, and tests replace them with recorders.
That is how "a deletion always asks first" is an automated test rather than a
promise.

## Performance

Measured on a release build, on tmpfs, with 20 000 files in one folder:

| Step | Time |
| --- | --- |
| `FileExplorer::list` (read, stat, sort) | about 110 ms |
| Navigate and paint in the list view | about 140 ms in total |

What matters:

- **One `lstat` per entry** (plus one `stat` for symlinks). The first version
  went through `std::filesystem::directory_entry` accessors, which cost up to
  four system calls per entry and took 330 ms for the same folder.
- **Uniform row heights** in the list view, so Qt does not measure every row.
- **No per-file I/O for icons.** The MIME type is guessed from the file name
  and icons are cached by name.
- **Search stats only what matches the name**, so a search for one file in a
  large tree mostly reads directory entries.

Listing still happens on the GUI thread. That is fine for local disks and is
the first thing to change for slow network mounts; see the limitations in the
README.

## Testing

| Suite | Tests | Needs |
| --- | --- | --- |
| `fm_core_tests` | 152 | nothing |
| `fm_ui_tests` | 68 | Qt, `offscreen` platform |

Engine tests work on real files in a temporary directory rather than on a
mocked filesystem: the behaviours worth testing (permissions, symlinks,
cross-device moves, partial copies) are exactly the ones a mock would get
wrong. Permission tests skip themselves when run as root.

`docs/superpowers/` holds the original design document and the
implementation plan the project was built from.
