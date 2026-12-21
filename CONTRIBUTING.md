# Contributing

## Getting started

```bash
cmake --preset dev
cmake --build --preset dev
ctest --preset dev
```

The `dev` preset is a debug build with `-Wall -Wextra -Wpedantic -Werror`.
Before opening a pull request, also run the suite under the sanitizers:

```bash
cmake --preset asan && cmake --build --preset asan && ctest --preset asan
```

## Rules of the code base

- **The engine does not know Qt.** Nothing under `include/` or `src/`
  (except `src/main.cpp`) may include a Qt header. If a feature needs the
  filesystem, it belongs in `fm_core` with a test; the UI only calls it.
- **The engine does not throw.** Use the `std::error_code` overloads of
  `std::filesystem` and return `Result<T>` or an `OperationReport`.
- **Never follow symlinks** in recursive code. Use `lstat`, not `stat`, to
  decide what something is.
- **Never shell out.** No `system`, `popen` or `QProcess` for file handling.
- **Deletion is confirmed** in the UI and guarded by
  `FileOperations::isProtectedPath` in the engine.
- **Tests come first.** Write the failing test, then the code. Engine tests
  use `tests/TempDir.hpp` and must not touch anything outside it. UI tests
  replace dialogs through `UserPrompts` so nothing blocks.
- Ownership is expressed with values, `std::unique_ptr` and
  `std::shared_ptr`; raw pointers are non-owning. Qt widgets owned by their
  parent are the one exception.

## Where things go

| You want to… | Look at |
| --- | --- |
| change how folders are listed or sorted | `src/core/FileExplorer.cpp` |
| change copy, move or delete behaviour | `src/operations/FileOperations.cpp` |
| change trash behaviour | `src/operations/Trash.cpp` |
| add a search criterion | `include/search/FileSearch.hpp`, then `parseSearchText` in `ui/SearchWorker.cpp` |
| add a column | `ui/FileListModel.cpp` |
| add a menu action or shortcut | `ui/FileManagerWindow*.cpp` |
| change colours | `ui/resources/*.qss` and `ui/ThemeManager.cpp` |

## Commits

Short imperative subject with a conventional prefix (`feat:`, `fix:`,
`docs:`, `test:`, `refactor:`, `build:`), one logical change per commit.
