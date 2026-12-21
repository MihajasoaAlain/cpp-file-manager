# C++ File Manager Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** A Qt 6 Widgets file manager for Linux with a Qt-free C++20 engine, async operations, tests and documentation.

**Architecture:** `fm_core` is a static library (pure C++20, `std::filesystem`, no Qt) holding exploration, metadata, operations, trash, search and navigation history. `fm_ui` is a static library of Qt classes (model, workers, window, dialogs) and `cpp-file-manager` is the executable. Core functions never throw; they return `Result<T>` or an `OperationReport`.

**Tech Stack:** C++20, CMake ≥ 3.21 with presets, Qt 6 Widgets, GoogleTest, ASan/UBSan.

**Spec:** `docs/superpowers/specs/2026-12-21-cpp-file-manager-design.md`

## Global Constraints

- C++20, `-Wall -Wextra -Wpedantic`, warnings are errors in the `dev` and `asan` presets.
- Everything in namespace `fm`. Headers in `include/<module>/`, sources in `src/<module>/`, Qt classes in `ui/`.
- `fm_core` must not include or link Qt.
- No `system`, `popen`, `exec*` or `QProcess` for file manipulation.
- Core code uses the `std::error_code` overloads of `std::filesystem`; no exception leaves a public core function.
- No owning raw pointers. Qt parent ownership is allowed for widgets.
- Every delete path in the UI goes through a confirmation dialog.
- Symlinks are never followed during recursive copy, delete or size computation.
- Each task ends with `cmake --build --preset dev && ctest --preset dev` passing, then a commit.

## Review Focus

1. A source directory copied or moved into itself or one of its descendants: rejected with `InvalidArgument`, nothing created. (Task 6)
2. A copy that fails or is cancelled midway through a file: the partial destination file is removed. (Task 6)
3. An unreadable subdirectory inside a recursive copy or search: reported or counted, and the rest continues. (Tasks 6, 8)
4. Broken and cyclic symlinks in listing and search: listed as symlinks, never followed into a loop, no crash. (Tasks 3, 8)
5. The current directory vanishing or becoming unreadable while displayed: refresh shows an error and the window stays usable. (Tasks 3, 9)

---

## File Structure

```
CMakeLists.txt, CMakePresets.json, .gitignore, README.md, LICENSE
include/core/{Error,Result,FileEntry,FileExplorer,FileMetadata}.hpp
include/operations/{FileOperations,Trash}.hpp
include/search/FileSearch.hpp
include/navigation/NavigationManager.hpp
src/core/{Error,FileExplorer,FileMetadata}.cpp
src/operations/{FileOperations,Trash}.cpp
src/search/FileSearch.cpp
src/navigation/NavigationManager.cpp
src/main.cpp
ui/{FileManagerWindow,FileListModel,FileOperationWorker,SearchWorker,
    PropertiesDialog,ThemeManager,Settings}.{hpp,cpp}
ui/resources/{resources.qrc,dark.qss,light.qss}
tests/{TempDir.hpp,ResultTest,NavigationManagerTest,FileExplorerTest,
       FileMetadataTest,FileOperationsTest,TrashTest,FileSearchTest,
       FileListModelTest,FileOperationWorkerTest}.cpp
docs/ARCHITECTURE.md
```

---

### Task 1: Project scaffold, `Error` and `Result`

**Files:** `CMakeLists.txt`, `CMakePresets.json`, `.gitignore`, `include/core/Error.hpp`, `include/core/Result.hpp`, `src/core/Error.cpp`, `tests/CMakeLists.txt`, `tests/TempDir.hpp`, `tests/ResultTest.cpp`

**Produces:**

```cpp
namespace fm {
enum class ErrorCode { NotFound, PermissionDenied, AlreadyExists, NotADirectory,
                       InvalidArgument, Protected, Cancelled, IoError };
struct Error { ErrorCode code; std::filesystem::path path; std::string message; };
Error makeError(const std::error_code& ec, const std::filesystem::path& path);
Error makeError(ErrorCode code, const std::filesystem::path& path, std::string message);
std::string_view toString(ErrorCode);

template <typename T> class Result {           // holds std::variant<T, Error>
public:
    Result(T value); Result(Error error);
    bool ok() const; explicit operator bool() const;
    const T& value() const&; T& value() &; T&& value() &&;
    const Error& error() const;
};
}
// tests/TempDir.hpp: RAII class fm::test::TempDir with path(), writeFile(rel, content), mkdir(rel)
```

CMake: options `FM_BUILD_TESTS` (ON), `FM_BUILD_APP` (ON), `FM_ENABLE_SANITIZERS` (OFF, adds `-fsanitize=address,undefined -fno-omit-frame-pointer`). Presets `dev` (Debug, Ninja, `build/dev`), `release`, `asan` (`build/asan`), each with build and test presets. GoogleTest via `find_package(GTest)` with `FetchContent` fallback. One test executable `fm_core_tests`, registered with `gtest_discover_tests`.

- [ ] Write `ResultTest.cpp`: `Result<int>(42)` is ok with value 42; `Result<int>(makeError(ErrorCode::NotFound, "/x", "m"))` is not ok with code `NotFound`; `makeError(std::make_error_code(std::errc::permission_denied), p).code == PermissionDenied`; same for `no_such_file_or_directory → NotFound`, `file_exists → AlreadyExists`, `not_a_directory → NotADirectory`, anything else → `IoError`.
- [ ] Build fails (headers missing). Implement. `cmake --preset dev && cmake --build --preset dev && ctest --preset dev` passes.
- [ ] Commit `build: scaffold project with Error and Result`.

### Task 2: `NavigationManager`

**Files:** `include/navigation/NavigationManager.hpp`, `src/navigation/NavigationManager.cpp`, `tests/NavigationManagerTest.cpp`

**Produces:**

```cpp
class NavigationManager {
public:
    void navigateTo(const std::filesystem::path& p);   // pushes current to back, clears forward; no-op if p == current
    bool canGoBack() const; bool canGoForward() const;
    std::optional<std::filesystem::path> back();       // returns new current
    std::optional<std::filesystem::path> forward();
    const std::filesystem::path& current() const;      // empty before first navigateTo
    const std::vector<std::filesystem::path>& backHistory() const;
    void clear();
};
```

- [ ] Tests: empty state; `a→b→c`, `back()` gives `b` then `a` then `nullopt`; `forward()` restores; navigating after `back()` clears forward; navigating to the current path adds no entry; history is capped at 100 entries.
- [ ] Fail, implement, pass, commit `feat: add navigation history`.

### Task 3: `FileEntry` and `FileExplorer`

**Files:** `include/core/FileEntry.hpp`, `include/core/FileExplorer.hpp`, `src/core/FileExplorer.cpp`, `tests/FileExplorerTest.cpp`

**Produces:**

```cpp
enum class FileType { Regular, Directory, Other };
struct FileEntry {
    std::filesystem::path path; std::string name; std::string extension; // lower-case, no dot
    FileType type = FileType::Regular;   // type of the target when a symlink resolves
    bool isSymlink = false; bool isBrokenSymlink = false; bool isHidden = false;
    std::uintmax_t size = 0;             // 0 for directories
    std::chrono::system_clock::time_point modified{};
    bool isDirectory() const;
};
FileEntry makeEntry(const std::filesystem::path& p);  // never throws; fills what it can

enum class SortKey { Name, Size, Type, Modified };
struct ListOptions { bool showHidden = false; SortKey sortKey = SortKey::Name;
                     bool ascending = true; bool directoriesFirst = true; };
class IFileExplorer { public: virtual ~IFileExplorer() = default;
    virtual Result<std::vector<FileEntry>> list(const std::filesystem::path& dir,
                                                const ListOptions& opts) const = 0; };
class FileExplorer final : public IFileExplorer {
public:
    Result<std::vector<FileEntry>> list(const std::filesystem::path&, const ListOptions&) const override;
    static void sort(std::vector<FileEntry>& entries, const ListOptions& opts);
    static std::filesystem::path homeDirectory();     // $HOME, else getpwuid, else "/"
};
```

Name sort is case-insensitive with the raw name as tie-break. Type sort compares extension then name. `directoriesFirst` holds in both directions.

- [ ] Tests: lists files and dirs; hidden excluded by default and included with `showHidden`; each sort key ascending and descending; directories first; missing dir → `NotFound`; a file path → `NotADirectory`; dir with mode `000` → `PermissionDenied` (skip when `geteuid()==0`); symlink to dir has `isSymlink` and `type==Directory`; broken symlink has `isBrokenSymlink`; a symlink pointing at its own parent is listed once (Review Focus 4); listing a dir removed after creation → `NotFound` (Review Focus 5).
- [ ] Fail, implement, pass, commit `feat: add directory exploration`.

### Task 4: `FileMetadata`

**Files:** `include/core/FileMetadata.hpp`, `src/core/FileMetadata.cpp`, `tests/FileMetadataTest.cpp`

**Produces:**

```cpp
struct FileProperties {
    std::string name; std::filesystem::path path; FileType type; std::string typeDescription;
    std::uintmax_t size = 0;
    std::chrono::system_clock::time_point modified{}, accessed{}, statusChanged{};
    std::optional<std::chrono::system_clock::time_point> created;   // statx btime when the fs provides it
    std::string permissions;   // "drwxr-xr-x"
    unsigned mode = 0;         // e.g. 0755
    std::string owner, group;  // name, or numeric id as text when unresolved
    bool isSymlink = false; std::filesystem::path symlinkTarget;
};
class FileMetadata {
public:
    static Result<FileProperties> read(const std::filesystem::path& p);   // lstat + statx
    static std::string permissionsToString(unsigned mode);                 // 10 chars incl. type char
    static std::string formatSize(std::uintmax_t bytes);                   // "0 B", "1.0 KiB", "1.5 MiB"
    static Result<std::uintmax_t> directorySize(const std::filesystem::path& dir,
                                                const std::atomic<bool>* cancel = nullptr);
};
```

`typeDescription`: "Folder", "Symbolic link", "<EXT> file", "File", or "Special file". Owner lookup uses `getpwuid_r`/`getgrgid_r`.

- [ ] Tests: `permissionsToString(0100644)=="-rw-r--r--"`, `040755 → "drwxr-xr-x"`, `0120777 → "lrwxrwxrwx"`, setuid/sticky bits (`04755 → "-rwsr-xr-x"`, `041777 → "drwxrwxrwt"`); `formatSize` for 0, 1023, 1024, 1536, 1048576; `read` on a 5-byte file gives size 5, type Regular, mode `0640` after chmod, owner equal to the current user; symlink reports target; missing → `NotFound`; `directorySize` sums nested files and counts a symlink as the link, not the target.
- [ ] Fail, implement, pass, commit `feat: add file metadata`.

### Task 5: `FileOperations` — create, rename, validation

**Files:** `include/operations/FileOperations.hpp`, `src/operations/FileOperations.cpp`, `tests/FileOperationsTest.cpp`

**Produces:**

```cpp
enum class ConflictPolicy { Fail, Skip, Overwrite, KeepBoth };
struct Progress { std::uintmax_t bytesDone = 0, bytesTotal = 0;
                  std::size_t itemsDone = 0, itemsTotal = 0; std::filesystem::path current; };
struct OperationContext { std::function<void(const Progress&)> onProgress;
                          const std::atomic<bool>* cancel = nullptr;
                          ConflictPolicy conflict = ConflictPolicy::Fail; };
struct OperationReport { std::size_t succeeded = 0, skipped = 0; std::vector<Error> errors;
                         bool cancelled = false; bool ok() const; };  // ok: no errors, not cancelled

class IFileOperations { public: virtual ~IFileOperations() = default;
    virtual Result<std::filesystem::path> createFile(const std::filesystem::path& dir, const std::string& name) = 0;
    virtual Result<std::filesystem::path> createDirectory(const std::filesystem::path& dir, const std::string& name) = 0;
    virtual Result<std::filesystem::path> rename(const std::filesystem::path& p, const std::string& newName) = 0;
    virtual OperationReport copy(const std::vector<std::filesystem::path>& sources, const std::filesystem::path& destDir, const OperationContext& ctx) = 0;
    virtual OperationReport move(const std::vector<std::filesystem::path>& sources, const std::filesystem::path& destDir, const OperationContext& ctx) = 0;
    virtual OperationReport remove(const std::vector<std::filesystem::path>& sources, const OperationContext& ctx) = 0;
};
class FileOperations final : public IFileOperations { /* overrides */ 
public:
    static bool isValidName(std::string_view name);   // non-empty, not "." or "..", no '/' or NUL, ≤ 255 bytes
    static bool isProtectedPath(const std::filesystem::path& p);  // "/", $HOME, or a direct child of "/"
    static std::filesystem::path uniquePath(const std::filesystem::path& p); // "a.txt" → "a (1).txt", "a (2).txt"…
    static constexpr std::size_t kChunkSize = 1 << 20;
};
```

`createFile` uses `open(O_CREAT|O_EXCL|O_WRONLY, 0644)` so it never truncates.

- [ ] Tests: `isValidName` table (`""`, `"."`, `".."`, `"a/b"`, 256 chars invalid; `"a b.txt"`, `".hidden"`, 255 chars valid); create file and dir; creating an existing name → `AlreadyExists` and the existing file's content is untouched; invalid name → `InvalidArgument`; create in a read-only dir → `PermissionDenied`; rename works; rename onto an existing name → `AlreadyExists`; rename of a missing path → `NotFound`; `uniquePath` sequence; `isProtectedPath("/")`, `("/usr")`, `(home)` true and `(home/"x")` false.
- [ ] Fail, implement (copy/move/remove may be stubs returning an `IoError` until Tasks 6–7), pass, commit `feat: add create and rename operations`.

### Task 6: `FileOperations` — copy and move

**Files:** modify `src/operations/FileOperations.cpp`, `tests/FileOperationsTest.cpp`

Copy plan: a first pass counts items and bytes (lstat, no following). Files are copied with `read`/`write` in `kChunkSize` chunks, checking `cancel` and calling `onProgress` per chunk; mode is preserved with `fchmod`. Symlinks are recreated with `copy_symlink`. Directories are created then recursed. A file that fails or is cancelled midway is unlinked. Move tries `rename(2)`; on `EXDEV` it copies then removes the source only if the copy fully succeeded. Conflict handling applies to each top-level destination; with `Overwrite` a directory merges into an existing directory and files replace files.

- [ ] Tests: copy one file (content and mode equal); copy a nested tree; copy several sources, `succeeded == n`; copy a symlink stays a symlink with the same target; conflict `Fail` → one `AlreadyExists` error and destination untouched; `Skip` → `skipped == 1`; `Overwrite` replaces content; `KeepBoth` creates `name (1).ext`; copying a file into its own directory with `KeepBoth` duplicates it; copy dir into itself and into its descendant → `InvalidArgument`, nothing created (Review Focus 1); progress callback ends with `bytesDone == bytesTotal` and is called more than once for a 3 MiB file; cancel flag set from the callback on a 3 MiB file → `cancelled`, partial destination absent (Review Focus 2); tree with one unreadable subdir → one `PermissionDenied` error, sibling files copied (Review Focus 3, skip as root); missing source → `NotFound` and other sources still processed; destination not a directory → `NotADirectory`; move file, move tree, move conflict policies, move into itself rejected, source gone after move.
- [ ] Fail, implement, pass, commit `feat: add copy and move with progress and cancellation`.

### Task 7: Permanent delete and `Trash`

**Files:** `include/operations/Trash.hpp`, `src/operations/Trash.cpp`, modify `FileOperations.cpp`, `tests/TrashTest.cpp`, `tests/FileOperationsTest.cpp`

**Produces:**

```cpp
class Trash {
public:
    explicit Trash(std::filesystem::path root = defaultRoot());  // root contains files/ and info/
    static std::filesystem::path defaultRoot();   // $XDG_DATA_HOME/Trash or ~/.local/share/Trash
    Result<std::filesystem::path> moveToTrash(const std::filesystem::path& p); // returns path inside files/
    OperationReport moveToTrash(const std::vector<std::filesystem::path>& sources, const OperationContext& ctx);
    bool canTrash(const std::filesystem::path& p) const;  // same device as root (st_dev of nearest existing ancestor)
    const std::filesystem::path& root() const;
};
```

`.trashinfo` content is exactly `[Trash Info]\nPath=<percent-encoded absolute path>\nDeletionDate=<YYYY-MM-DDThh:mm:ss local>\n`. The info file is created with `O_EXCL` first to reserve the name, then the item is renamed into `files/`; if the rename fails the info file is removed. `EXDEV` → `InvalidArgument` with message "different filesystem". `remove` and `moveToTrash` refuse `isProtectedPath` with `ErrorCode::Protected`. `remove` unlinks symlinks without following and reports progress per item.

- [ ] Tests (trash root is a `TempDir`): trashing a file moves it to `files/` and writes a matching `.trashinfo` with the encoded original path (space → `%20`) and a parseable date; trashing two files of the same name yields distinct names; trashing a directory keeps its contents; missing source → `NotFound`; protected path → `Protected`; `canTrash` true inside the same temp filesystem. `remove`: file, nested tree, symlink to dir removes the link and keeps the target, missing → `NotFound`, protected → `Protected` with the path still present, cancellation stops before the remaining sources, unwritable parent → `PermissionDenied` (skip as root).
- [ ] Fail, implement, pass, commit `feat: add trash and permanent delete`.

### Task 8: `FileSearch`

**Files:** `include/search/FileSearch.hpp`, `src/search/FileSearch.cpp`, `tests/FileSearchTest.cpp`

**Produces:**

```cpp
enum class TypeFilter { Any, FilesOnly, DirectoriesOnly };
struct SearchQuery { std::filesystem::path root; std::string namePattern;
                     std::vector<std::string> extensions;   // lower-case, no dot; empty = any
                     bool recursive = true; bool includeHidden = false; bool caseSensitive = false;
                     TypeFilter type = TypeFilter::Any; std::size_t maxResults = 0; }; // 0 = unlimited
struct SearchStats { std::size_t matched = 0, visited = 0, unreadable = 0; bool cancelled = false; bool truncated = false; };
class FileSearch {
public:
    Result<SearchStats> search(const SearchQuery& q, const std::function<void(const FileEntry&)>& onMatch,
                               const std::atomic<bool>* cancel = nullptr) const;
    static bool matchesName(std::string_view name, std::string_view pattern, bool caseSensitive);
    static std::vector<std::string> parseExtensions(std::string_view text);  // ".CPP, hpp;txt" → {"cpp","hpp","txt"}
    static std::vector<FileEntry> filter(const std::vector<FileEntry>& in, const SearchQuery& q); // same predicate, in memory
};
```

A pattern containing `*` or `?` is a glob over the whole name; otherwise a substring. Empty pattern matches everything. The walk uses a manual stack of `directory_iterator`s with `error_code`, does not descend into symlinked directories, and skips hidden directories entirely unless `includeHidden`.

- [ ] Tests: `matchesName` table (`"report.txt"` vs `"rep"`, `"REP"` insensitive and sensitive, `"*.txt"`, `"r?port*"`, `"*"`, `""`, `"x"`); `parseExtensions`; substring search recursive finds nested matches; non-recursive finds only top level; extension filter alone; name and extension combined; hidden excluded then included; `FilesOnly` and `DirectoriesOnly`; `maxResults = 2` sets `truncated`; cancel flag set in `onMatch` stops with `cancelled`; an unreadable subdir increments `unreadable` and other results still arrive (Review Focus 3, skip as root); a symlink cycle (`a/loop → a`) terminates and the link itself can match (Review Focus 4); root missing → `NotFound`; `filter` agrees with `search` on the same tree.
- [ ] Fail, implement, pass, commit `feat: add file search`.

### Task 9: Qt shell — browsing

**Files:** `ui/Settings.*`, `ui/ThemeManager.*`, `ui/FileListModel.*`, `ui/FileManagerWindow.*`, `ui/resources/*`, `src/main.cpp`, `tests/FileListModelTest.cpp`, CMake targets `fm_ui`, `cpp-file-manager`, `fm_ui_tests`

**Produces:**

```cpp
QString toQString(const std::filesystem::path&);  std::filesystem::path toPath(const QString&);  // ui/PathUtils.hpp, native 8-bit safe

class FileListModel : public QAbstractTableModel {   // columns: Name, Size, Type, Modified
public:
    enum Column { Name, Size, Type, Modified, ColumnCount };
    enum Roles { PathRole = Qt::UserRole + 1, IsDirRole };
    void setEntries(std::vector<fm::FileEntry> entries);
    const fm::FileEntry& entryAt(int row) const;
    int rowForPath(const std::filesystem::path&) const;   // -1 when absent
};
class Settings { /* QSettings wrapper: theme(), viewMode(), showHidden(), sortKey(), sortAscending(),
                    favourites(), geometry(), and setters */ };
class ThemeManager { public: enum class Theme { Light, Dark };
    static void apply(QApplication&, Theme); static Theme fromString(const QString&); };
class FileManagerWindow : public QMainWindow {
public:
    FileManagerWindow(std::shared_ptr<fm::IFileExplorer>, std::shared_ptr<fm::IFileOperations>,
                      std::shared_ptr<fm::Trash>, QWidget* parent = nullptr);
    void navigateTo(const std::filesystem::path&, bool addToHistory = true);
};
```

Window layout: toolbar (Back, Forward, Up, Home, Refresh, address `QLineEdit`, search `QLineEdit`, view toggle, theme toggle, hidden toggle); left `QListWidget` sidebar (Home, Desktop, Documents, Downloads, Music, Pictures, Videos where they exist, Trash, Root, then user favourites); centre `QStackedWidget` with a `QTreeView` (details) and a `QListView` in icon mode (grid) sharing one model and one selection model; status bar "N folders, M files" plus selection count and size. Sorting is done by the core (`ListOptions`) when a header section is clicked. A failed listing shows the error in a message box and keeps the previous directory; a failed refresh of the current directory walks up to the nearest existing ancestor (Review Focus 5). Icons from `QIcon::fromTheme` by type with `QFileIconProvider`/`QStyle` fallback. Symlinks show an italic name.

Shortcuts: Alt+Left, Alt+Right, Alt+Up, Alt+Home, F5, Ctrl+L (address), Ctrl+F (search), Ctrl+H (hidden), Ctrl+1 / Ctrl+2 (list / grid), Enter (open), Backspace (up).

- [ ] `FileListModelTest` (QCoreApplication, no display): row and column counts; `DisplayRole` for name, size text via `FileMetadata::formatSize` (empty for directories), type text; `PathRole`; `rowForPath`; `setEntries` emits `modelReset`.
- [ ] Implement. Verify `QT_QPA_PLATFORM=offscreen ./build/dev/cpp-file-manager --self-check` exits 0: the flag constructs the window, navigates to a temp directory with three entries, asserts the model has three rows, and quits. Files open with `QDesktopServices::openUrl`.
- [ ] Commit `feat: add Qt browsing interface`.

### Task 10: Qt — operations, async worker, context menu

**Files:** `ui/FileOperationWorker.*`, modify `ui/FileManagerWindow.*`, `tests/FileOperationWorkerTest.cpp`

**Produces:**

```cpp
struct OperationRequest { enum class Kind { Copy, Move, Trash, Delete } kind;
                          std::vector<std::filesystem::path> sources; std::filesystem::path destination;
                          fm::ConflictPolicy conflict = fm::ConflictPolicy::Fail; };
class FileOperationWorker : public QObject {      // moved to a QThread owned by the window
    Q_OBJECT
public:
    FileOperationWorker(std::shared_ptr<fm::IFileOperations>, std::shared_ptr<fm::Trash>);
public slots:  void run(const OperationRequest&);
               void cancel();                      // thread-safe; sets the atomic flag
signals:       void progress(quint64 bytesDone, quint64 bytesTotal, int itemsDone, int itemsTotal, QString current);
               void finished(OperationRequest request, fm::OperationReport report);
};
```

Progress signals are throttled to one per 50 ms plus the final one. The window shows a `QProgressBar` and Cancel button in the status bar while an operation runs and queues further requests. When a report holds `AlreadyExists` errors, the window asks Skip / Overwrite / Keep both / Cancel once and re-runs those sources with the chosen policy. Other errors are listed in one dialog. Context menu: Open, Cut, Copy, Paste, Rename, Move to Trash, Delete permanently, New Folder, New File, Add to favourites, Properties. Shortcuts: Ctrl+C, Ctrl+X, Ctrl+V, F2, Delete (trash), Shift+Delete (permanent), Ctrl+Shift+N (folder), Ctrl+N (file), Ctrl+A. Both delete paths confirm first, naming the item or the count; permanent delete's default button is Cancel. When `Trash::canTrash` is false the dialog offers permanent deletion instead. Clipboard uses `text/uri-list` plus `x-special/gnome-copied-files` so it interoperates with other file managers.

- [ ] `FileOperationWorkerTest` (QCoreApplication + `QSignalSpy`): copy request emits `finished` with `succeeded == 1` and the file exists; `cancel()` during a large copy yields `cancelled`; a trash request lands in the injected trash root.
- [ ] Implement, extend `--self-check` to create, rename, copy and trash an entry through the window's slots with confirmations bypassed only by the self-check flag. Pass, commit `feat: add asynchronous file operations to the UI`.

### Task 11: Qt — search and properties

**Files:** `ui/SearchWorker.*`, `ui/PropertiesDialog.*`, modify `ui/FileManagerWindow.*`

`SearchWorker` (QObject on its own thread): slot `start(fm::SearchQuery)`, `cancel()`, signals `matches(QList<fm::FileEntry>)` batched every 100 ms or 200 entries, `finished(fm::SearchStats)`. Search bar syntax: free text is the name pattern; tokens `ext:cpp,hpp` set extensions; a checkbox menu on the search field toggles Recursive. Enter starts a search under the current directory and shows results in the same views with the Type column replaced by the parent folder; Escape or clearing the field returns to the directory. Typing without Enter filters the current listing live through `FileSearch::filter`. Status bar shows "N results (M folders unreadable)". `maxResults` is 10 000.

`PropertiesDialog` shows every `FileProperties` field; for directories the size is computed on a `QtConcurrent` task with a cancel flag tied to the dialog's lifetime. Multi-selection shows count and total size.

- [ ] Extend `--self-check`: search for `*.txt` in the temp tree and assert the result count. Add a `parseSearchText(QString) → fm::SearchQuery` free function in `SearchWorker.hpp` with tests in `FileListModelTest.cpp` (`"report ext:txt,md"` → pattern `"report"`, extensions `{"txt","md"}`; `"ext:.CPP"` → empty pattern, `{"cpp"}`).
- [ ] Implement, pass, commit `feat: add search and properties dialog`.

### Task 12: Sanitizers, performance, documentation

**Files:** `README.md`, `LICENSE` (MIT), `docs/ARCHITECTURE.md`, `CONTRIBUTING.md`, fixes as found

- [ ] `cmake --preset asan && cmake --build --preset asan && ctest --preset asan` passes with no sanitizer report; run `--self-check` under ASan too (`ASAN_OPTIONS=detect_leaks=0` only if a Qt-internal leak is the sole report, and say so in the README).
- [ ] Performance: generate a 20 000-file directory in a temp dir, time `FileExplorer::list` and the model reset; fix anything over 500 ms (reserve, avoid per-entry extra `stat`, uniform row heights on the tree view). Record the measured numbers in `docs/ARCHITECTURE.md`.
- [ ] README: features, screenshot placeholder path `docs/screenshot.png` only if a screenshot is actually captured, dependencies for Arch (`pacman -S qt6-base cmake ninja gtest`) and Debian/Ubuntu/Fedora, build, run, test, sanitizer and GDB instructions, shortcut table, usage examples including search syntax, limitations (synchronous listing, trash only on the home filesystem, no restore-from-trash UI, no drag and drop, no thumbnails). `docs/ARCHITECTURE.md`: layer diagram, each class's responsibility, error model, threading model, design decisions with reasons.
- [ ] Commit `docs: add README and architecture notes`.
