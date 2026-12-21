#include "operations/FileOperations.hpp"

#include "core/FileExplorer.hpp"

#include <cerrno>
#include <system_error>

#include <fcntl.h>
#include <stdio.h>
#include <sys/stat.h>
#include <unistd.h>

namespace fs = std::filesystem;

namespace fm {

namespace {

std::error_code lastError() { return {errno, std::generic_category()}; }

/// True when something, even a dangling symlink, occupies `p`.
bool occupied(const fs::path& p) {
    std::error_code ec;
    return fs::exists(fs::symlink_status(p, ec));
}

/// Absolute, without "." / ".." components and without a trailing slash.
fs::path normalized(const fs::path& p) {
    std::error_code ec;
    fs::path abs = fs::absolute(p, ec);
    if (ec) return p;
    abs = abs.lexically_normal();
    if (!abs.has_filename() && abs.has_relative_path()) abs = abs.parent_path();
    return abs;
}

Error invalidName(const fs::path& where, const std::string& name) {
    return makeError(ErrorCode::InvalidArgument, where / name,
                     "Invalid name: a name cannot be empty, \".\" or \"..\", contain \"/\" "
                     "or exceed 255 bytes");
}

} // namespace

// --- helpers ---------------------------------------------------------------

bool FileOperations::isValidName(std::string_view name) {
    if (name.empty() || name.size() > 255) return false;
    if (name == "." || name == "..") return false;
    return name.find('/') == std::string_view::npos && name.find('\0') == std::string_view::npos;
}

bool FileOperations::isProtectedPath(const fs::path& p) {
    if (p.empty()) return true;
    const fs::path n = normalized(p);
    if (n == n.root_path()) return true;
    if (n.parent_path() == n.root_path()) return true;
    return n == normalized(FileExplorer::homeDirectory());
}

fs::path FileOperations::uniquePath(const fs::path& p) {
    if (!occupied(p)) return p;
    const fs::path parent = p.parent_path();
    const std::string stem = p.stem().string();
    const std::string ext = p.extension().string();
    for (unsigned n = 1;; ++n) {
        fs::path candidate = parent / (stem + " (" + std::to_string(n) + ")" + ext);
        if (!occupied(candidate)) return candidate;
    }
}

// --- create and rename -----------------------------------------------------

Result<fs::path> FileOperations::createFile(const fs::path& dir, const std::string& name) {
    if (!isValidName(name)) return invalidName(dir, name);
    const fs::path target = dir / name;
    // O_EXCL makes creation atomic: an existing file is never opened, so it
    // can never be truncated, even if it appears between a check and the call.
    const int fd = ::open(target.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0644);
    if (fd < 0) return makeError(lastError(), target);
    ::close(fd);
    return target;
}

Result<fs::path> FileOperations::createDirectory(const fs::path& dir, const std::string& name) {
    if (!isValidName(name)) return invalidName(dir, name);
    const fs::path target = dir / name;
    if (::mkdir(target.c_str(), 0755) != 0) return makeError(lastError(), target);
    return target;
}

Result<fs::path> FileOperations::rename(const fs::path& p, const std::string& newName) {
    if (!isValidName(newName)) return invalidName(p.parent_path(), newName);
    if (!occupied(p)) return makeError(ErrorCode::NotFound, p, "No such file or directory");

    const fs::path target = p.parent_path() / newName;
    if (target == p) return target;

    // RENAME_NOREPLACE refuses atomically when the target exists. Filesystems
    // without support for the flag get a check followed by a plain rename.
    if (::renameat2(AT_FDCWD, p.c_str(), AT_FDCWD, target.c_str(), RENAME_NOREPLACE) == 0) {
        return target;
    }
    if (errno != EINVAL && errno != ENOSYS) return makeError(lastError(), target);

    if (occupied(target)) {
        return makeError(ErrorCode::AlreadyExists, target, "File exists");
    }
    std::error_code ec;
    fs::rename(p, target, ec);
    if (ec) return makeError(ec, target);
    return target;
}

// --- copy, move, remove ----------------------------------------------------

OperationReport FileOperations::copy(const std::vector<fs::path>&, const fs::path& destDir,
                                     const OperationContext&) {
    OperationReport report;
    report.errors.push_back(makeError(ErrorCode::IoError, destDir, "Not implemented"));
    return report;
}

OperationReport FileOperations::move(const std::vector<fs::path>&, const fs::path& destDir,
                                     const OperationContext&) {
    OperationReport report;
    report.errors.push_back(makeError(ErrorCode::IoError, destDir, "Not implemented"));
    return report;
}

OperationReport FileOperations::remove(const std::vector<fs::path>&, const OperationContext&) {
    OperationReport report;
    report.errors.push_back(makeError(ErrorCode::IoError, {}, "Not implemented"));
    return report;
}

} // namespace fm
