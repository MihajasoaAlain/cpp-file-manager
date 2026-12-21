#pragma once

#include "core/FileEntry.hpp"
#include "core/Result.hpp"

#include <filesystem>
#include <vector>

namespace fm {

enum class SortKey { Name, Size, Type, Modified };

struct ListOptions {
    bool showHidden = false;
    SortKey sortKey = SortKey::Name;
    bool ascending = true;
    bool directoriesFirst = true;
};

/// Reads directory contents. An interface so that the UI can be driven by a
/// fake in tests and so that other back ends (archives, remote locations)
/// could be added without touching the views.
class IFileExplorer {
public:
    virtual ~IFileExplorer() = default;

    /// Lists the entries of `dir`, filtered and sorted according to `opts`.
    /// Fails with NotFound, NotADirectory or PermissionDenied.
    virtual Result<std::vector<FileEntry>> list(const std::filesystem::path& dir,
                                                const ListOptions& opts) const = 0;
};

class FileExplorer final : public IFileExplorer {
public:
    Result<std::vector<FileEntry>> list(const std::filesystem::path& dir,
                                        const ListOptions& opts) const override;

    /// Sorts in place. Name order is case-insensitive; directories stay
    /// before files in both directions when `directoriesFirst` is set.
    static void sort(std::vector<FileEntry>& entries, const ListOptions& opts);

    /// $HOME, else the passwd entry of the current user, else "/".
    static std::filesystem::path homeDirectory();
};

} // namespace fm
