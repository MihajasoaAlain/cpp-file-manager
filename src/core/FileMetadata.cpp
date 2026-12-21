#include "core/FileMetadata.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cerrno>
#include <cstdio>
#include <vector>

#include <fcntl.h>
#include <grp.h>
#include <pwd.h>
#include <sys/stat.h>
#include <unistd.h>

namespace fs = std::filesystem;

namespace fm {

namespace {

std::chrono::system_clock::time_point toTimePoint(std::int64_t seconds, std::int64_t nanoseconds) {
    const auto sinceEpoch = std::chrono::seconds(seconds) + std::chrono::nanoseconds(nanoseconds);
    return std::chrono::system_clock::time_point(
        std::chrono::duration_cast<std::chrono::system_clock::duration>(sinceEpoch));
}

std::size_t lookupBufferSize(int name) {
    const long hint = ::sysconf(name);
    return hint > 0 ? static_cast<std::size_t>(hint) : 4096;
}

std::string userName(uid_t uid) {
    std::vector<char> buffer(lookupBufferSize(_SC_GETPW_R_SIZE_MAX));
    struct passwd pwd {};
    struct passwd* result = nullptr;
    if (::getpwuid_r(uid, &pwd, buffer.data(), buffer.size(), &result) == 0 && result != nullptr) {
        return result->pw_name;
    }
    return std::to_string(uid);
}

std::string groupName(gid_t gid) {
    std::vector<char> buffer(lookupBufferSize(_SC_GETGR_R_SIZE_MAX));
    struct group grp {};
    struct group* result = nullptr;
    if (::getgrgid_r(gid, &grp, buffer.data(), buffer.size(), &result) == 0 && result != nullptr) {
        return result->gr_name;
    }
    return std::to_string(gid);
}

std::string describe(const fs::path& p, bool isSymlink, FileType type) {
    if (isSymlink) return "Symbolic link";
    if (type == FileType::Directory) return "Folder";
    if (type == FileType::Other) return "Special file";
    std::string ext = p.extension().string();
    if (ext.size() <= 1) return "File";
    ext.erase(0, 1);
    std::transform(ext.begin(), ext.end(), ext.begin(),
                   [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
    return ext + " file";
}

} // namespace

Result<FileProperties> FileMetadata::read(const fs::path& p) {
    std::error_code ec;
    fs::path absolute = p.is_absolute() ? p : fs::absolute(p, ec).lexically_normal();
    if (ec) return makeError(ec, p);
    // "dir/" and "dir/." name the directory itself; drop the empty last part.
    if (!absolute.has_filename() && absolute.has_relative_path()) {
        absolute = absolute.parent_path();
    }

    struct stat st {};
    if (::lstat(absolute.c_str(), &st) != 0) {
        return makeError(std::error_code(errno, std::generic_category()), p);
    }

    FileProperties props;
    props.path = absolute;
    props.name = absolute.has_filename() ? absolute.filename().string() : absolute.string();
    props.size = static_cast<std::uintmax_t>(st.st_size);
    props.modified = toTimePoint(st.st_mtim.tv_sec, st.st_mtim.tv_nsec);
    props.accessed = toTimePoint(st.st_atim.tv_sec, st.st_atim.tv_nsec);
    props.statusChanged = toTimePoint(st.st_ctim.tv_sec, st.st_ctim.tv_nsec);
    props.mode = st.st_mode & 07777u;
    props.permissions = permissionsToString(st.st_mode);
    props.owner = userName(st.st_uid);
    props.group = groupName(st.st_gid);
    props.isSymlink = S_ISLNK(st.st_mode);

    // Birth time is optional: it needs statx() and a filesystem that keeps it.
    struct statx stx {};
    if (::statx(AT_FDCWD, absolute.c_str(), AT_SYMLINK_NOFOLLOW, STATX_BTIME, &stx) == 0 &&
        (stx.stx_mask & STATX_BTIME) != 0) {
        props.created = toTimePoint(stx.stx_btime.tv_sec, stx.stx_btime.tv_nsec);
    }

    mode_t targetMode = st.st_mode;
    bool resolved = true;
    if (props.isSymlink) {
        props.symlinkTarget = fs::read_symlink(absolute, ec);
        struct stat target {};
        resolved = ::stat(absolute.c_str(), &target) == 0;
        if (resolved) targetMode = target.st_mode;
    }
    if (!resolved) {
        props.type = FileType::Other;
    } else if (S_ISDIR(targetMode)) {
        props.type = FileType::Directory;
    } else if (S_ISREG(targetMode)) {
        props.type = FileType::Regular;
    } else {
        props.type = FileType::Other;
    }
    props.typeDescription = describe(absolute, props.isSymlink, props.type);
    return props;
}

std::string FileMetadata::permissionsToString(unsigned mode) {
    std::string out(10, '-');
    switch (mode & S_IFMT) {
    case S_IFDIR: out[0] = 'd'; break;
    case S_IFLNK: out[0] = 'l'; break;
    case S_IFCHR: out[0] = 'c'; break;
    case S_IFBLK: out[0] = 'b'; break;
    case S_IFIFO: out[0] = 'p'; break;
    case S_IFSOCK: out[0] = 's'; break;
    default: break;
    }

    static constexpr std::array<unsigned, 9> bits = {S_IRUSR, S_IWUSR, S_IXUSR, S_IRGRP, S_IWGRP,
                                                     S_IXGRP, S_IROTH, S_IWOTH, S_IXOTH};
    static constexpr char letters[] = "rwxrwxrwx";
    for (std::size_t i = 0; i < bits.size(); ++i) {
        if (mode & bits[i]) out[i + 1] = letters[i];
    }

    // Special bits replace the execute column: lower case when execute is
    // also set, upper case when it is not.
    auto special = [&](unsigned bit, std::size_t column, char withExec, char withoutExec) {
        if (mode & bit) out[column] = out[column] == 'x' ? withExec : withoutExec;
    };
    special(S_ISUID, 3, 's', 'S');
    special(S_ISGID, 6, 's', 'S');
    special(S_ISVTX, 9, 't', 'T');
    return out;
}

std::string FileMetadata::formatSize(std::uintmax_t bytes) {
    if (bytes < 1024) return std::to_string(bytes) + " B";

    static constexpr std::array<const char*, 6> units = {"KiB", "MiB", "GiB", "TiB", "PiB", "EiB"};
    double value = static_cast<double>(bytes) / 1024.0;
    std::size_t unit = 0;
    while (value >= 1024.0 && unit + 1 < units.size()) {
        value /= 1024.0;
        ++unit;
    }
    char buffer[32];
    std::snprintf(buffer, sizeof buffer, "%.1f %s", value, units[unit]);
    return buffer;
}

Result<std::uintmax_t> FileMetadata::directorySize(const fs::path& dir,
                                                   const std::atomic<bool>* cancel) {
    std::error_code ec;
    // The iterator does not follow directory symlinks unless asked to.
    fs::recursive_directory_iterator it(dir, fs::directory_options::skip_permission_denied, ec);
    if (ec) return makeError(ec, dir);

    std::uintmax_t total = 0;
    for (const fs::recursive_directory_iterator end; it != end; it.increment(ec)) {
        if (ec) {
            // One unreadable corner must not void the whole measurement.
            ec.clear();
            continue;
        }
        if (cancel != nullptr && cancel->load(std::memory_order_relaxed)) {
            return makeError(ErrorCode::Cancelled, dir, "Cancelled");
        }
        struct stat st {};
        if (::lstat(it->path().c_str(), &st) == 0 && (S_ISREG(st.st_mode) || S_ISLNK(st.st_mode))) {
            total += static_cast<std::uintmax_t>(st.st_size);
        }
    }
    return total;
}

} // namespace fm
