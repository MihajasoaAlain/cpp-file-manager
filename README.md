# C++ File Manager

A file manager for Linux written in C++20 with Qt 6 Widgets. The engine is a
Qt-free library built on `std::filesystem` and POSIX; the interface is a thin
layer on top of it.

| Dark, list view | Light, grid view |
| --- | --- |
| ![Dark theme, list view](docs/screenshot-dark.png) | ![Light theme, grid view](docs/screenshot-light.png) |

## Features

**Browsing**
- List and grid views sharing one selection
- Back, forward, parent and home navigation with history
- Sidebar with standard folders, the trash and your own favourites
- Editable address bar (`~` and relative paths are understood)
- Sorting by name, size, type or date; hidden files on demand
- Light and dark themes

**File operations**
- New file, new folder, rename
- Copy, cut and paste of several items, interoperable with other file managers
- Move to trash (freedesktop.org Trash specification) or delete permanently
- A confirmation before every deletion
- Conflict handling: skip, replace or keep both
- Long operations run on a worker thread with a progress bar and a Cancel button

**Search**
- Type to filter the current folder
- Press Enter to search subfolders in the background
- Match by name, glob (`*.txt`, `report-??.pdf`) or extension (`ext:cpp,hpp`)

**Properties**
- Size, type, timestamps (including creation time where the filesystem records it)
- Linux permissions, owner and group, symlink target
- Folder sizes computed in the background

## Requirements

- Linux
- A C++20 compiler (GCC 11+ or Clang 14+)
- CMake 3.21+ and Ninja
- Qt 6.4+ (Widgets, Concurrent; Test for the UI tests)
- GoogleTest (downloaded automatically when not installed)

```bash
# Arch Linux
sudo pacman -S --needed base-devel cmake ninja qt6-base gtest

# Debian / Ubuntu
sudo apt install build-essential cmake ninja-build qt6-base-dev libgtest-dev

# Fedora
sudo dnf install gcc-c++ cmake ninja-build qt6-qtbase-devel gtest-devel
```

## Build and run

```bash
git clone <repository-url> cpp-file-manager
cd cpp-file-manager

cmake --preset release
cmake --build --preset release
./build/release/cpp-file-manager            # opens your home directory
./build/release/cpp-file-manager ~/Projects # or a folder of your choice
```

To install system-wide:

```bash
sudo cmake --install build/release
```

## Tests

```bash
cmake --preset dev
cmake --build --preset dev
ctest --preset dev
```

There are 220 tests: the engine tests need no display, and the UI tests run on
Qt's `offscreen` platform, so the whole suite works over SSH and in CI.

### Sanitizers

```bash
cmake --preset asan
cmake --build --preset asan
ctest --preset asan
```

The `asan` preset builds everything with AddressSanitizer and
UndefinedBehaviorSanitizer. The suite passes under it without reports.

### Debugging with GDB

The `dev` preset is a debug build:

```bash
gdb --args ./build/dev/cpp-file-manager /tmp
(gdb) break fm::FileOperations::copy
(gdb) run
```

To debug one test:

```bash
gdb --args ./build/dev/tests/fm_core_tests --gtest_filter='FileOperationsCopyTest.*'
```

## Usage

### Search syntax

| You type | It finds |
| --- | --- |
| `report` | names containing "report", ignoring case |
| `*.txt` | names matching the glob |
| `ext:cpp,hpp` | files with one of these extensions |
| `invoice ext:pdf` | PDF files whose name contains "invoice" |

Typing filters the current folder immediately. **Enter** searches subfolders;
**Esc** returns to the folder. "Search in Subfolders" in the Edit menu limits
the search to the current folder.

### Keyboard shortcuts

| Action | Shortcut |
| --- | --- |
| Back / Forward | Alt+Left / Alt+Right |
| Parent folder | Alt+Up or Backspace |
| Home | Alt+Home |
| Refresh | F5 or Ctrl+R |
| Edit location | Ctrl+L |
| Search | Ctrl+F |
| List view / Grid view | Ctrl+1 / Ctrl+2 |
| Show hidden files | Ctrl+H |
| Dark theme | Ctrl+Shift+D |
| New folder / New file | Ctrl+Shift+N / Ctrl+N |
| Cut / Copy / Paste | Ctrl+X / Ctrl+C / Ctrl+V |
| Select all | Ctrl+A |
| Rename | F2 |
| Move to trash | Delete |
| Delete permanently | Shift+Delete |
| Open containing folder | Ctrl+Enter |
| Add to favourites | Ctrl+D |
| Properties | Alt+Enter |
| Quit | Ctrl+Q |

### Using the engine on its own

`fm_core` has no Qt dependency and can be used from any C++20 program:

```cpp
#include "core/FileExplorer.hpp"
#include "operations/FileOperations.hpp"

fm::FileExplorer explorer;
fm::ListOptions options;
options.sortKey = fm::SortKey::Size;

if (auto listing = explorer.list("/var/log", options)) {
    for (const fm::FileEntry& entry : listing.value()) {
        std::cout << entry.name << '\t' << entry.size << '\n';
    }
} else {
    std::cerr << listing.error().message << '\n';   // e.g. "Permission denied"
}

fm::FileOperations operations;
fm::OperationContext context;
context.conflict = fm::ConflictPolicy::KeepBoth;
context.onProgress = [](const fm::Progress& p) {
    std::cout << p.bytesDone << " / " << p.bytesTotal << '\n';
};
const fm::OperationReport report = operations.copy({"/tmp/a.iso"}, "/mnt/backup", context);
```

## Project layout

```
include/        public headers of the engine (core, operations, search, navigation)
src/            engine sources and main.cpp
ui/             Qt classes and resources (style sheets)
tests/          GoogleTest suites for the engine and the UI
docs/           architecture notes, screenshots, design and plan
```

See [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md) for the design and the
reasons behind it, and [CONTRIBUTING.md](CONTRIBUTING.md) to get started.

## Safety

- Nothing is deleted without a confirmation, and the default button of the
  permanent-delete dialog is Cancel.
- `/`, its direct children and your home directory can be neither trashed nor
  deleted; the check is in the engine, not the interface.
- Symbolic links are never followed when copying, deleting or measuring a tree.
- Copies are written to a temporary file and renamed into place, so a failed or
  cancelled copy leaves no partial file and a failed overwrite keeps the
  original.
- No shell is ever invoked; every operation is a direct system call.

## Known limitations

- The trash is write-only: there is no restore or "empty trash" command. Items
  can be restored with any other file manager that follows the freedesktop.org
  specification. Deleting inside the trash folder leaves the matching
  `.trashinfo` file behind.
- Only the home trash is supported. Items on another filesystem (a USB drive,
  for example) cannot be trashed; the application offers to delete them
  permanently instead.
- Listing a folder is synchronous. Twenty thousand files take about 0.1 s; a
  folder on a slow network mount will block the window while it loads.
- Folders are not watched: changes made by other programs appear after a
  refresh (F5).
- No drag and drop, tabs, thumbnails, archive support or mounting of devices.
- Name sorting is case-insensitive for ASCII only and is not locale-aware.
- File names that are not valid UTF-8 are displayed with replacement
  characters. They can be opened, renamed and deleted, but not passed through
  the clipboard.
- Ownership and extended attributes are not preserved by copies; permissions
  and modification time are.
- The interface is in English only.

## License

[MIT](LICENSE)
