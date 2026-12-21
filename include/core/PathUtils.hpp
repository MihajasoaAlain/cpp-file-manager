#pragma once

#include <algorithm>
#include <filesystem>
#include <system_error>

namespace fm {

/// Absolute form of `p` without "." or ".." components and without a
/// trailing slash. Purely lexical: symlinks are not resolved.
inline std::filesystem::path normalizedPath(const std::filesystem::path& p) {
    std::error_code ec;
    std::filesystem::path abs = std::filesystem::absolute(p, ec);
    if (ec) return p;
    abs = abs.lexically_normal();
    if (!abs.has_filename() && abs.has_relative_path()) abs = abs.parent_path();
    return abs;
}

/// True when `child` is `parent` or lies below it. Whole path components are
/// compared, so "/data-backup" is not inside "/data". Both paths should be
/// normalized or canonical.
inline bool isWithin(const std::filesystem::path& child, const std::filesystem::path& parent) {
    return std::mismatch(parent.begin(), parent.end(), child.begin(), child.end()).first ==
           parent.end();
}

} // namespace fm
