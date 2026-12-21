#include "operations/FileOperations.hpp"

#include "core/FileExplorer.hpp"

#include <algorithm>
#include <cerrno>
#include <cstdlib>
#include <optional>
#include <system_error>
#include <utility>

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


// --- machinery shared by copy, move and remove -------------------------------

namespace {

/// Closes a file descriptor on scope exit.
class Fd {
public:
    explicit Fd(int fd) : fd_(fd) {}
    ~Fd() { reset(); }
    Fd(const Fd&) = delete;
    Fd& operator=(const Fd&) = delete;

    int get() const { return fd_; }
    bool valid() const { return fd_ >= 0; }
    /// Closes now and reports whether close() succeeded.
    bool reset() {
        if (fd_ < 0) return true;
        const int rc = ::close(fd_);
        fd_ = -1;
        return rc == 0;
    }

private:
    int fd_;
};

/// Unlinks a file on scope exit unless release() was called. Guarantees that
/// an interrupted copy never leaves a partial file behind.
class PendingFile {
public:
    explicit PendingFile(std::string path) : path_(std::move(path)) {}
    ~PendingFile() {
        if (!path_.empty()) ::unlink(path_.c_str());
    }
    PendingFile(const PendingFile&) = delete;
    PendingFile& operator=(const PendingFile&) = delete;

    const std::string& path() const { return path_; }
    void release() { path_.clear(); }

private:
    std::string path_;
};

struct Totals {
    std::uintmax_t bytes = 0;
    std::size_t items = 0;
};

/// Counts the items and bytes below `p` without following symlinks.
/// Unreadable parts are simply not counted.
void measure(const fs::path& p, Totals& totals) {
    struct stat st {};
    if (::lstat(p.c_str(), &st) != 0) return;
    ++totals.items;
    if (S_ISREG(st.st_mode)) {
        totals.bytes += static_cast<std::uintmax_t>(st.st_size);
    } else if (S_ISDIR(st.st_mode)) {
        std::error_code ec;
        for (fs::directory_iterator it(p, ec), end; !ec && it != end; it.increment(ec)) {
            measure(it->path(), totals);
        }
    }
}

/// State of one running operation: progress counters, cancellation and the
/// report being filled in.
class Job {
public:
    Job(const OperationContext& ctx, OperationReport& report) : ctx_(ctx), report_(report) {}

    void addTotals(const Totals& t) {
        progress_.bytesTotal += t.bytes;
        progress_.itemsTotal += t.items;
    }

    /// Checks the cancellation flag; once cancelled, stays cancelled.
    bool cancelled() {
        if (ctx_.cancel != nullptr && ctx_.cancel->load(std::memory_order_relaxed)) {
            report_.cancelled = true;
        }
        return report_.cancelled;
    }

    void bytesDone(std::uintmax_t n, const fs::path& current) {
        progress_.bytesDone += n;
        emit(current);
    }

    void itemDone(const fs::path& current) {
        ++progress_.itemsDone;
        emit(current);
    }

    void done(const Totals& t, const fs::path& current) {
        progress_.bytesDone += t.bytes;
        progress_.itemsDone += t.items;
        emit(current);
    }

    void fail(Error error) { report_.errors.push_back(std::move(error)); }

    OperationReport& report() { return report_; }

private:
    void emit(const fs::path& current) {
        if (!ctx_.onProgress) return;
        progress_.current = current;
        ctx_.onProgress(progress_);
    }

    const OperationContext& ctx_;
    OperationReport& report_;
    Progress progress_;
};

bool sameObject(const struct stat& a, const struct stat& b) {
    return a.st_dev == b.st_dev && a.st_ino == b.st_ino;
}

/// True when `child` is `parent` or lies below it. Compares whole path
/// components, so "/data-backup" is not inside "/data".
bool isWithin(const fs::path& child, const fs::path& parent) {
    const auto [p, c] = std::mismatch(parent.begin(), parent.end(), child.begin(), child.end());
    (void)c;
    return p == parent.end();
}

bool copyItem(Job& job, const fs::path& src, const fs::path& dest, bool merge);

bool copyFile(Job& job, const fs::path& src, const fs::path& dest, const struct stat& st,
              bool merge) {
    Fd in(::open(src.c_str(), O_RDONLY | O_CLOEXEC | O_NOFOLLOW));
    if (!in.valid()) {
        job.fail(makeError(lastError(), src));
        return false;
    }

    struct stat existing {};
    if (::lstat(dest.c_str(), &existing) == 0) {
        if (!merge) {
            job.fail(makeError(ErrorCode::AlreadyExists, dest, "File exists"));
            return false;
        }
        if (S_ISDIR(existing.st_mode)) {
            job.fail(makeError(ErrorCode::AlreadyExists, dest,
                               "Cannot replace a folder with a file"));
            return false;
        }
    }

    // Write into a temporary file next to the destination and rename it into
    // place once complete. A failed or cancelled copy therefore never leaves
    // a truncated file, and an overwrite keeps the old file until the new one
    // is fully written.
    std::string tempName = (dest.parent_path() / ".fm-copy-XXXXXX").string();
    Fd out(::mkostemp(tempName.data(), O_CLOEXEC));
    if (!out.valid()) {
        job.fail(makeError(lastError(), dest));
        return false;
    }
    PendingFile pending(tempName);

    std::vector<char> buffer(FileOperations::kChunkSize);
    for (;;) {
        if (job.cancelled()) return false;

        const ssize_t got = ::read(in.get(), buffer.data(), buffer.size());
        if (got < 0) {
            if (errno == EINTR) continue;
            job.fail(makeError(lastError(), src));
            return false;
        }
        if (got == 0) break;

        ssize_t written = 0;
        while (written < got) {
            const ssize_t n = ::write(out.get(), buffer.data() + written,
                                      static_cast<std::size_t>(got - written));
            if (n < 0) {
                if (errno == EINTR) continue;
                job.fail(makeError(lastError(), dest));
                return false;
            }
            written += n;
        }
        job.bytesDone(static_cast<std::uintmax_t>(got), src);
    }

    // Best effort: a filesystem that cannot store modes or times (FAT, some
    // network mounts) should not turn a complete copy into a failure.
    ::fchmod(out.get(), st.st_mode & 07777);
    const struct timespec times[2] = {st.st_atim, st.st_mtim};
    ::futimens(out.get(), times);

    if (!out.reset()) {
        job.fail(makeError(lastError(), dest));
        return false;
    }
    if (::rename(pending.path().c_str(), dest.c_str()) != 0) {
        job.fail(makeError(lastError(), dest));
        return false;
    }
    pending.release();
    job.itemDone(src);
    return true;
}

bool copySymlink(Job& job, const fs::path& src, const fs::path& dest, bool merge) {
    struct stat existing {};
    if (::lstat(dest.c_str(), &existing) == 0) {
        if (!merge || S_ISDIR(existing.st_mode)) {
            job.fail(makeError(ErrorCode::AlreadyExists, dest,
                               merge ? "Cannot replace a folder with a link" : "File exists"));
            return false;
        }
        if (::unlink(dest.c_str()) != 0) {
            job.fail(makeError(lastError(), dest));
            return false;
        }
    }
    std::error_code ec;
    fs::copy_symlink(src, dest, ec);
    if (ec) {
        job.fail(makeError(ec, dest));
        return false;
    }
    job.itemDone(src);
    return true;
}

bool copyDirectory(Job& job, const fs::path& src, const fs::path& dest, const struct stat& st,
                   bool merge) {
    // Open the source first: an unreadable directory is reported without
    // leaving an empty shell at the destination.
    std::error_code ec;
    fs::directory_iterator it(src, ec);
    if (ec) {
        job.fail(makeError(ec, src));
        return false;
    }

    bool created = true;
    // Owner-only while filling it, so a read-only source directory can still
    // be populated; the real mode is applied afterwards.
    if (::mkdir(dest.c_str(), 0700) != 0) {
        struct stat existing {};
        const int savedErrno = errno;
        const bool mergeable = savedErrno == EEXIST && merge &&
                               ::lstat(dest.c_str(), &existing) == 0 && S_ISDIR(existing.st_mode);
        if (!mergeable) {
            job.fail(savedErrno == EEXIST
                         ? makeError(ErrorCode::AlreadyExists, dest,
                                     "Cannot replace a file with a folder")
                         : makeError(std::error_code(savedErrno, std::generic_category()), dest));
            return false;
        }
        created = false;
    }

    bool ok = true;
    for (const fs::directory_iterator end; it != end; it.increment(ec)) {
        if (ec) break;
        if (!copyItem(job, it->path(), dest / it->path().filename(), merge)) ok = false;
        if (job.report().cancelled) break;
    }
    if (ec) {
        job.fail(makeError(ec, src));
        ok = false;
    }

    if (created) ::chmod(dest.c_str(), st.st_mode & 07777);
    if (job.report().cancelled) return false;
    job.itemDone(src);
    return ok;
}

/// Copies one item to exactly `dest`. With `merge`, existing files are
/// replaced and existing directories are filled in. Returns true only when
/// the item and everything below it was copied.
bool copyItem(Job& job, const fs::path& src, const fs::path& dest, bool merge) {
    if (job.cancelled()) return false;

    struct stat st {};
    if (::lstat(src.c_str(), &st) != 0) {
        job.fail(makeError(lastError(), src));
        return false;
    }
    if (S_ISLNK(st.st_mode)) return copySymlink(job, src, dest, merge);
    if (S_ISDIR(st.st_mode)) return copyDirectory(job, src, dest, st, merge);
    if (S_ISREG(st.st_mode)) return copyFile(job, src, dest, st, merge);

    job.fail(makeError(ErrorCode::InvalidArgument, src,
                       "Special files (sockets, pipes, devices) are not copied"));
    job.itemDone(src);
    return false;
}

/// Deletes `p` and everything below it without following symlinks. With a
/// job, progress is reported and cancellation honoured.
bool removeTree(Job* job, const fs::path& p, std::vector<Error>& errors) {
    if (job != nullptr && job->cancelled()) return false;

    struct stat st {};
    if (::lstat(p.c_str(), &st) != 0) {
        errors.push_back(makeError(lastError(), p));
        return false;
    }

    if (S_ISDIR(st.st_mode)) {
        std::error_code ec;
        bool ok = true;
        fs::directory_iterator it(p, ec);
        if (ec) {
            errors.push_back(makeError(ec, p));
            return false;
        }
        for (const fs::directory_iterator end; it != end; it.increment(ec)) {
            if (ec) break;
            if (!removeTree(job, it->path(), errors)) ok = false;
            if (job != nullptr && job->report().cancelled) return false;
        }
        if (ec) {
            errors.push_back(makeError(ec, p));
            ok = false;
        }
        if (!ok) return false; // children remain; rmdir could only fail
        if (::rmdir(p.c_str()) != 0) {
            errors.push_back(makeError(lastError(), p));
            return false;
        }
    } else if (::unlink(p.c_str()) != 0) {
        errors.push_back(makeError(lastError(), p));
        return false;
    }

    if (job != nullptr) job->itemDone(p);
    return true;
}

/// Where a top-level source ends up after applying the conflict policy.
struct Target {
    fs::path dest;
    bool merge = false;
    struct stat sourceStat {};
};

enum class Transfer { Copy, Move };

/// Validates one top-level source against the destination directory and
/// applies the conflict policy. Returns nullopt when the source must not be
/// processed; the reason has then been recorded in the report.
std::optional<Target> resolveTarget(Transfer kind, const fs::path& src, const fs::path& destDir,
                                    const fs::path& canonicalDestDir, ConflictPolicy policy,
                                    OperationReport& report) {
    Target target;
    if (::lstat(src.c_str(), &target.sourceStat) != 0) {
        report.errors.push_back(makeError(lastError(), src));
        return std::nullopt;
    }
    const bool srcIsDir = S_ISDIR(target.sourceStat.st_mode);

    const fs::path name = normalized(src).filename();
    if (name.empty()) {
        report.errors.push_back(
            makeError(ErrorCode::InvalidArgument, src, "The filesystem root cannot be transferred"));
        return std::nullopt;
    }
    target.dest = destDir / name;

    if (srcIsDir) {
        std::error_code ec;
        const fs::path canonicalSrc = fs::canonical(src, ec);
        if (!ec && isWithin(canonicalDestDir, canonicalSrc)) {
            report.errors.push_back(
                makeError(ErrorCode::InvalidArgument, src,
                          kind == Transfer::Copy ? "Cannot copy a folder into itself"
                                                 : "Cannot move a folder into itself"));
            return std::nullopt;
        }
    }

    struct stat existing {};
    if (::lstat(target.dest.c_str(), &existing) != 0) return target; // free

    const bool samePlace = sameObject(existing, target.sourceStat);
    if (kind == Transfer::Move && samePlace) {
        ++report.skipped; // already where it should be
        return std::nullopt;
    }

    switch (policy) {
    case ConflictPolicy::Fail:
        report.errors.push_back(makeError(ErrorCode::AlreadyExists, target.dest, "File exists"));
        return std::nullopt;
    case ConflictPolicy::Skip:
        ++report.skipped;
        return std::nullopt;
    case ConflictPolicy::KeepBoth:
        target.dest = FileOperations::uniquePath(target.dest);
        return target;
    case ConflictPolicy::Overwrite:
        if (samePlace) {
            report.errors.push_back(makeError(ErrorCode::InvalidArgument, src,
                                              "Source and destination are the same"));
            return std::nullopt;
        }
        if (srcIsDir != static_cast<bool>(S_ISDIR(existing.st_mode))) {
            report.errors.push_back(
                makeError(ErrorCode::AlreadyExists, target.dest,
                          srcIsDir ? "Cannot replace a file with a folder"
                                   : "Cannot replace a folder with a file"));
            return std::nullopt;
        }
        target.merge = true;
        return target;
    }
    return std::nullopt;
}

std::optional<Error> checkDestinationDirectory(const fs::path& destDir) {
    struct stat st {};
    if (::stat(destDir.c_str(), &st) != 0) return makeError(lastError(), destDir);
    if (!S_ISDIR(st.st_mode)) {
        return makeError(ErrorCode::NotADirectory, destDir, "Not a directory");
    }
    return std::nullopt;
}

/// Moves one item to exactly `dest`.
bool moveItem(Job& job, const fs::path& src, const fs::path& dest, bool merge,
              const struct stat& st) {
    if (job.cancelled()) return false;

    if (merge && S_ISDIR(st.st_mode)) {
        // Both are directories: move the children one by one so that items
        // only present at the destination survive.
        std::error_code ec;
        std::vector<fs::path> children;
        for (fs::directory_iterator it(src, ec), end; !ec && it != end; it.increment(ec)) {
            children.push_back(it->path());
        }
        if (ec) {
            job.fail(makeError(ec, src));
            return false;
        }

        bool ok = true;
        for (const fs::path& child : children) {
            struct stat childStat {};
            if (::lstat(child.c_str(), &childStat) != 0) {
                job.fail(makeError(lastError(), child));
                ok = false;
                continue;
            }
            const fs::path childDest = dest / child.filename();
            struct stat existing {};
            const bool taken = ::lstat(childDest.c_str(), &existing) == 0;
            if (taken && S_ISDIR(childStat.st_mode) != S_ISDIR(existing.st_mode)) {
                job.fail(makeError(ErrorCode::AlreadyExists, childDest,
                                   S_ISDIR(childStat.st_mode)
                                       ? "Cannot replace a file with a folder"
                                       : "Cannot replace a folder with a file"));
                ok = false;
                continue;
            }
            if (!moveItem(job, child, childDest, taken, childStat)) ok = false;
            if (job.report().cancelled) return false;
        }
        if (!ok) return false;
        if (::rmdir(src.c_str()) != 0) {
            job.fail(makeError(lastError(), src));
            return false;
        }
        job.itemDone(src);
        return true;
    }

    Totals subtree;
    measure(src, subtree);
    if (::rename(src.c_str(), dest.c_str()) == 0) {
        job.done(subtree, src);
        return true;
    }
    if (errno != EXDEV) {
        job.fail(makeError(lastError(), src));
        return false;
    }

    // Different filesystem: copy, and delete the source only when the copy
    // is known to be complete.
    if (!copyItem(job, src, dest, merge)) return false;
    return removeTree(nullptr, src, job.report().errors);
}

} // namespace

// --- copy, move, remove ----------------------------------------------------

OperationReport FileOperations::copy(const std::vector<fs::path>& sources, const fs::path& destDir,
                                     const OperationContext& ctx) {
    OperationReport report;
    if (sources.empty()) return report;
    if (auto error = checkDestinationDirectory(destDir)) {
        report.errors.push_back(std::move(*error));
        return report;
    }

    Job job(ctx, report);
    Totals totals;
    for (const fs::path& src : sources) measure(src, totals);
    job.addTotals(totals);

    std::error_code ec;
    const fs::path canonicalDest = fs::weakly_canonical(destDir, ec);

    for (const fs::path& src : sources) {
        if (job.cancelled()) break;
        const auto target =
            resolveTarget(Transfer::Copy, src, destDir, canonicalDest, ctx.conflict, report);
        if (!target) continue;
        if (copyItem(job, src, target->dest, target->merge)) ++report.succeeded;
    }
    return report;
}

OperationReport FileOperations::move(const std::vector<fs::path>& sources, const fs::path& destDir,
                                     const OperationContext& ctx) {
    OperationReport report;
    if (sources.empty()) return report;
    if (auto error = checkDestinationDirectory(destDir)) {
        report.errors.push_back(std::move(*error));
        return report;
    }

    Job job(ctx, report);
    Totals totals;
    for (const fs::path& src : sources) measure(src, totals);
    job.addTotals(totals);

    std::error_code ec;
    const fs::path canonicalDest = fs::weakly_canonical(destDir, ec);

    for (const fs::path& src : sources) {
        if (job.cancelled()) break;
        const auto target =
            resolveTarget(Transfer::Move, src, destDir, canonicalDest, ctx.conflict, report);
        if (!target) continue;
        if (moveItem(job, src, target->dest, target->merge, target->sourceStat)) {
            ++report.succeeded;
        }
    }
    return report;
}

OperationReport FileOperations::remove(const std::vector<fs::path>&, const OperationContext&) {
    OperationReport report;
    report.errors.push_back(makeError(ErrorCode::IoError, {}, "Not implemented"));
    return report;
}

} // namespace fm
