#pragma once

#include "core/Result.hpp"
#include "operations/FileOperations.hpp"

#include <filesystem>
#include <vector>

namespace fm {

/// A freedesktop.org trash directory ("home trash" of the Trash
/// specification): items are moved into `<root>/files` and described by a
/// matching `<root>/info/<name>.trashinfo`, so that any compliant file
/// manager can list and restore them.
///
/// Only items on the same filesystem as the trash can be trashed, because
/// trashing is a rename. See canTrash().
class Trash {
public:
    explicit Trash(std::filesystem::path root = defaultRoot());

    /// $XDG_DATA_HOME/Trash, or ~/.local/share/Trash.
    static std::filesystem::path defaultRoot();

    /// Moves `p` into the trash and returns its new location inside
    /// `files/`. Fails with Protected for protected locations and with
    /// InvalidArgument when `p` lives on another filesystem.
    Result<std::filesystem::path> moveToTrash(const std::filesystem::path& p);

    /// Trashes several items, reporting progress per item.
    OperationReport moveToTrash(const std::vector<std::filesystem::path>& sources,
                                const OperationContext& ctx);

    /// Whether `p` is on the same filesystem as this trash.
    bool canTrash(const std::filesystem::path& p) const;

    const std::filesystem::path& root() const { return root_; }
    std::filesystem::path filesDirectory() const { return root_ / "files"; }
    std::filesystem::path infoDirectory() const { return root_ / "info"; }

    /// Percent-encodes a path for the `Path=` key of a .trashinfo file.
    static std::string encodePath(const std::filesystem::path& p);

private:
    std::filesystem::path root_;
};

} // namespace fm
