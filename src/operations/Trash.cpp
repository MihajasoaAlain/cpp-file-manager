#include "operations/Trash.hpp"

#include "core/FileExplorer.hpp"
#include "core/PathUtils.hpp"

#include <cerrno>
#include <cstdlib>
#include <ctime>
#include <string>
#include <utility>

#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

namespace fs = std::filesystem;

namespace fm {

namespace {

std::error_code lastError() { return {errno, std::generic_category()}; }

bool occupied(const fs::path& p) {
    std::error_code ec;
    return fs::exists(fs::symlink_status(p, ec));
}

std::string deletionDate() {
    const std::time_t now = std::time(nullptr);
    struct tm local {};
    ::localtime_r(&now, &local);
    char buffer[32];
    std::strftime(buffer, sizeof buffer, "%Y-%m-%dT%H:%M:%S", &local);
    return buffer;
}

bool writeAll(int fd, const std::string& data) {
    std::size_t written = 0;
    while (written < data.size()) {
        const ssize_t n = ::write(fd, data.data() + written, data.size() - written);
        if (n < 0) {
            if (errno == EINTR) continue;
            return false;
        }
        written += static_cast<std::size_t>(n);
    }
    return true;
}

/// "name.ext" for attempt 0, then "name (1).ext", "name (2).ext", ...
std::string slotName(const fs::path& original, unsigned attempt) {
    if (attempt == 0) return original.filename().string();
    return original.stem().string() + " (" + std::to_string(attempt) + ")" +
           original.extension().string();
}

} // namespace

Trash::Trash(fs::path root) : root_(std::move(root)) {}

fs::path Trash::defaultRoot() {
    // The XDG base directory specification ignores relative values.
    if (const char* data = std::getenv("XDG_DATA_HOME"); data != nullptr && data[0] == '/') {
        return fs::path(data) / "Trash";
    }
    return FileExplorer::homeDirectory() / ".local" / "share" / "Trash";
}

std::string Trash::encodePath(const fs::path& p) {
    static constexpr char hex[] = "0123456789ABCDEF";
    std::string out;
    for (const char ch : p.string()) {
        const auto c = static_cast<unsigned char>(ch);
        const bool unreserved = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
                                (c >= '0' && c <= '9') || c == '-' || c == '.' || c == '_' ||
                                c == '~' || c == '/';
        if (unreserved) {
            out += ch;
        } else {
            out += '%';
            out += hex[c >> 4];
            out += hex[c & 0x0F];
        }
    }
    return out;
}

Result<fs::path> Trash::moveToTrash(const fs::path& p) {
    if (FileOperations::isProtectedPath(p)) {
        return makeError(ErrorCode::Protected, p,
                         "This location is protected and cannot be moved to the trash");
    }

    struct stat st {};
    if (::lstat(p.c_str(), &st) != 0) return makeError(lastError(), p);

    const fs::path source = normalizedPath(p);
    std::error_code ec;
    if (S_ISDIR(st.st_mode)) {
        const fs::path canonicalSource = fs::canonical(source, ec);
        const fs::path canonicalRoot = fs::weakly_canonical(root_, ec);
        if (!ec && isWithin(canonicalRoot, canonicalSource)) {
            return makeError(ErrorCode::InvalidArgument, p,
                             "The trash cannot be moved into itself");
        }
    }

    const bool createdRoot = fs::create_directories(root_, ec);
    if (ec) return makeError(ec, root_);
    if (createdRoot) fs::permissions(root_, fs::perms::owner_all, ec); // 0700, per the spec
    fs::create_directories(filesDirectory(), ec);
    if (ec) return makeError(ec, filesDirectory());
    fs::create_directories(infoDirectory(), ec);
    if (ec) return makeError(ec, infoDirectory());

    const std::string info =
        "[Trash Info]\nPath=" + encodePath(source) + "\nDeletionDate=" + deletionDate() + "\n";

    for (unsigned attempt = 0;; ++attempt) {
        const std::string name = slotName(source, attempt);
        const fs::path infoPath = infoDirectory() / (name + ".trashinfo");
        const fs::path filePath = filesDirectory() / name;

        // Creating the info file exclusively reserves the name atomically,
        // as the specification requires.
        const int fd = ::open(infoPath.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600);
        if (fd < 0) {
            if (errno == EEXIST) continue;
            return makeError(lastError(), infoPath);
        }
        const bool wrote = writeAll(fd, info);
        const int writeErrno = errno;
        const bool closed = ::close(fd) == 0;
        if (!wrote || !closed) {
            const std::error_code failure(wrote ? errno : writeErrno, std::generic_category());
            ::unlink(infoPath.c_str());
            return makeError(failure, infoPath);
        }

        if (occupied(filePath)) { // leftover without an info file; pick another slot
            ::unlink(infoPath.c_str());
            continue;
        }

        if (::rename(source.c_str(), filePath.c_str()) != 0) {
            const int renameErrno = errno;
            ::unlink(infoPath.c_str());
            if (renameErrno == EXDEV) {
                return makeError(ErrorCode::InvalidArgument, p,
                                 "The item is on a different filesystem than the trash");
            }
            return makeError(std::error_code(renameErrno, std::generic_category()), p);
        }
        return filePath;
    }
}

OperationReport Trash::moveToTrash(const std::vector<fs::path>& sources,
                                   const OperationContext& ctx) {
    OperationReport report;
    Progress progress;
    progress.itemsTotal = sources.size();

    for (const fs::path& src : sources) {
        if (ctx.cancel != nullptr && ctx.cancel->load(std::memory_order_relaxed)) {
            report.cancelled = true;
            break;
        }
        auto result = moveToTrash(src);
        if (result.ok()) {
            ++report.succeeded;
        } else {
            report.errors.push_back(result.error());
        }
        ++progress.itemsDone;
        progress.current = src;
        if (ctx.onProgress) ctx.onProgress(progress);
    }
    return report;
}

bool Trash::canTrash(const fs::path& p) const {
    struct stat item {};
    if (::lstat(p.c_str(), &item) != 0) return false;

    // The trash may not exist yet; its nearest existing ancestor tells which
    // filesystem it will be created on.
    fs::path probe = normalizedPath(root_);
    struct stat trash {};
    while (::stat(probe.c_str(), &trash) != 0) {
        if (!probe.has_relative_path()) return false;
        probe = probe.parent_path();
    }
    return item.st_dev == trash.st_dev;
}

} // namespace fm
