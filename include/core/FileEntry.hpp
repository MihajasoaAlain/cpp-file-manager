#pragma once

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <string>

namespace fm {

enum class FileType {
    Regular,
    Directory,
    Other, ///< sockets, FIFOs, devices, and symlinks whose target is missing
};

/// One row of a directory listing: everything the views need, gathered once.
struct FileEntry {
    std::filesystem::path path;
    std::string name;
    std::string extension; ///< lower-case, without the dot; empty for directories
    /// For a symlink this is the type of its target, so that a link to a
    /// directory can be opened like a directory.
    FileType type = FileType::Regular;
    bool isSymlink = false;
    bool isBrokenSymlink = false;
    bool isHidden = false;  ///< name starts with a dot
    std::uintmax_t size = 0; ///< bytes; 0 for directories
    std::chrono::system_clock::time_point modified{};

    bool isDirectory() const { return type == FileType::Directory; }
};

/// Describes `p`. Never throws: fields that cannot be read keep their
/// defaults (a vanished file yields type Other and size 0).
FileEntry makeEntry(const std::filesystem::path& p);

} // namespace fm
