#include "core/FileExplorer.hpp"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <string_view>

#include <pwd.h>
#include <sys/stat.h>
#include <unistd.h>

namespace fs = std::filesystem;

namespace fm {

namespace {

std::string toLower(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return s;
}

/// Three-way, byte-wise, ASCII case-insensitive comparison.
int compareNoCase(std::string_view a, std::string_view b) {
    const std::size_t n = std::min(a.size(), b.size());
    for (std::size_t i = 0; i < n; ++i) {
        const int ca = std::tolower(static_cast<unsigned char>(a[i]));
        const int cb = std::tolower(static_cast<unsigned char>(b[i]));
        if (ca != cb) return ca < cb ? -1 : 1;
    }
    if (a.size() == b.size()) return 0;
    return a.size() < b.size() ? -1 : 1;
}

/// Name order used as the final tie-break of every sort key, so that the
/// result is deterministic.
int compareNames(const FileEntry& a, const FileEntry& b) {
    if (const int c = compareNoCase(a.name, b.name); c != 0) return c;
    return a.name.compare(b.name);
}

std::chrono::system_clock::time_point toTimePoint(const struct timespec& ts) {
    const auto sinceEpoch = std::chrono::seconds(ts.tv_sec) + std::chrono::nanoseconds(ts.tv_nsec);
    return std::chrono::system_clock::time_point(
        std::chrono::duration_cast<std::chrono::system_clock::duration>(sinceEpoch));
}

/// Describes one path with a single lstat(), plus one stat() for symlinks.
/// Listing a large folder is dominated by these calls, so there must not be
/// more of them than necessary.
FileEntry entryFrom(const fs::path& path) {
    FileEntry e;
    e.path = path;
    e.name = path.filename().string();
    e.isHidden = !e.name.empty() && e.name.front() == '.';

    struct stat st {};
    if (::lstat(path.c_str(), &st) != 0) {
        e.type = FileType::Other; // vanished or unreadable
        return e;
    }
    e.isSymlink = S_ISLNK(st.st_mode);
    if (e.isSymlink && ::stat(path.c_str(), &st) != 0) {
        // Dangling, or a loop: there is no target to describe.
        e.type = FileType::Other;
        e.isBrokenSymlink = true;
        return e;
    }

    // From here on `st` describes the target, so that a link to a directory
    // can be opened like a directory.
    if (S_ISDIR(st.st_mode)) {
        e.type = FileType::Directory;
    } else if (S_ISREG(st.st_mode)) {
        e.type = FileType::Regular;
        e.size = static_cast<std::uintmax_t>(st.st_size);
    } else {
        e.type = FileType::Other;
    }

    if (e.type != FileType::Directory) {
        const std::string ext = path.extension().string();
        if (!ext.empty()) e.extension = toLower(ext.substr(1));
    }
    e.modified = toTimePoint(st.st_mtim);
    return e;
}

} // namespace

FileEntry makeEntry(const fs::path& p) { return entryFrom(p); }

Result<std::vector<FileEntry>> FileExplorer::list(const fs::path& dir,
                                                  const ListOptions& opts) const {
    std::error_code ec;
    const fs::file_status st = fs::status(dir, ec);
    if (ec && !fs::status_known(st)) return makeError(ec, dir);
    if (!fs::exists(st)) {
        return makeError(ErrorCode::NotFound, dir, "No such file or directory");
    }
    if (!fs::is_directory(st)) {
        return makeError(ErrorCode::NotADirectory, dir, "Not a directory");
    }

    fs::directory_iterator it(dir, ec);
    if (ec) return makeError(ec, dir);

    std::vector<FileEntry> entries;
    for (const fs::directory_iterator end; it != end; it.increment(ec)) {
        if (ec) return makeError(ec, dir);
        FileEntry e = entryFrom(it->path());
        if (e.isHidden && !opts.showHidden) continue;
        entries.push_back(std::move(e));
    }
    if (ec) return makeError(ec, dir);

    sort(entries, opts);
    return entries;
}

void FileExplorer::sort(std::vector<FileEntry>& entries, const ListOptions& opts) {
    auto compare = [&opts](const FileEntry& a, const FileEntry& b) -> int {
        switch (opts.sortKey) {
        case SortKey::Name:
            break;
        case SortKey::Size:
            if (a.size != b.size) return a.size < b.size ? -1 : 1;
            break;
        case SortKey::Type:
            if (const int c = a.extension.compare(b.extension); c != 0) return c;
            break;
        case SortKey::Modified:
            if (a.modified != b.modified) return a.modified < b.modified ? -1 : 1;
            break;
        }
        return compareNames(a, b);
    };

    std::sort(entries.begin(), entries.end(),
              [&](const FileEntry& a, const FileEntry& b) {
                  if (opts.directoriesFirst && a.isDirectory() != b.isDirectory()) {
                      return a.isDirectory();
                  }
                  const int c = compare(a, b);
                  return opts.ascending ? c < 0 : c > 0;
              });
}

fs::path FileExplorer::homeDirectory() {
    if (const char* home = std::getenv("HOME"); home != nullptr && *home != '\0') {
        return home;
    }
    long hint = ::sysconf(_SC_GETPW_R_SIZE_MAX);
    std::vector<char> buffer(hint > 0 ? static_cast<std::size_t>(hint) : 4096);
    struct passwd pwd {};
    struct passwd* result = nullptr;
    if (::getpwuid_r(::getuid(), &pwd, buffer.data(), buffer.size(), &result) == 0 &&
        result != nullptr && result->pw_dir != nullptr && *result->pw_dir != '\0') {
        return result->pw_dir;
    }
    return "/";
}

} // namespace fm
