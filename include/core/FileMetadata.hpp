#pragma once

#include "core/FileEntry.hpp"
#include "core/Result.hpp"

#include <atomic>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>

namespace fm {

/// Detailed properties of one filesystem object, as shown in the properties
/// dialog. For a symlink the values describe the link itself (as `ls -l`
/// does), except `type`, which is the type of the target.
struct FileProperties {
    std::string name;
    std::filesystem::path path; ///< absolute
    FileType type = FileType::Regular;
    std::string typeDescription; ///< "Folder", "TXT file", "Symbolic link", ...
    std::uintmax_t size = 0;
    std::chrono::system_clock::time_point modified{};
    std::chrono::system_clock::time_point accessed{};
    std::chrono::system_clock::time_point statusChanged{};
    /// Birth time; only some filesystems record it.
    std::optional<std::chrono::system_clock::time_point> created;
    std::string permissions; ///< e.g. "drwxr-xr-x"
    unsigned mode = 0;       ///< permission bits only, e.g. 0755
    std::string owner;       ///< user name, or the numeric id when unknown
    std::string group;
    bool isSymlink = false;
    std::filesystem::path symlinkTarget; ///< as stored in the link
};

class FileMetadata {
public:
    /// Reads the properties of `p` without following a final symlink.
    static Result<FileProperties> read(const std::filesystem::path& p);

    /// Formats a full st_mode value the way `ls -l` does: one type character
    /// followed by nine permission characters, with s/S and t/T for the
    /// setuid, setgid and sticky bits.
    static std::string permissionsToString(unsigned mode);

    /// Binary units with one decimal: "0 B", "1023 B", "1.0 KiB", "1.5 MiB".
    static std::string formatSize(std::uintmax_t bytes);

    /// Total size of everything below `dir`. Symlinks count as links and are
    /// never followed; unreadable subdirectories are skipped. Stops early
    /// with Cancelled when `*cancel` becomes true.
    static Result<std::uintmax_t> directorySize(const std::filesystem::path& dir,
                                                const std::atomic<bool>* cancel = nullptr);
};

} // namespace fm
