#pragma once

#include "core/Result.hpp"

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

namespace fm {

/// What to do when the destination of a copy or move already exists.
enum class ConflictPolicy {
    Fail,      ///< report AlreadyExists and leave the destination untouched
    Skip,      ///< leave the destination untouched, count the source as skipped
    Overwrite, ///< replace files; merge directories into existing directories
    KeepBoth,  ///< write next to the existing item under a numbered name
};

struct Progress {
    std::uintmax_t bytesDone = 0;
    std::uintmax_t bytesTotal = 0;
    std::size_t itemsDone = 0;
    std::size_t itemsTotal = 0;
    std::filesystem::path current; ///< the item being processed
};

/// Per-call options of a long-running operation.
struct OperationContext {
    /// Called from the thread running the operation, at least once per item
    /// and once per copied chunk.
    std::function<void(const Progress&)> onProgress;
    /// When non-null and set to true the operation stops at the next
    /// checkpoint and reports `cancelled`.
    const std::atomic<bool>* cancel = nullptr;
    ConflictPolicy conflict = ConflictPolicy::Fail;
};

/// Outcome of an operation over several sources. One failing source does not
/// stop the others; every failure is listed.
struct OperationReport {
    std::size_t succeeded = 0; ///< top-level sources fully processed
    std::size_t skipped = 0;   ///< top-level sources skipped by ConflictPolicy::Skip
    std::vector<Error> errors;
    bool cancelled = false;

    bool ok() const { return errors.empty() && !cancelled; }
};

/// Modifying operations. An interface so the UI and the worker thread can be
/// tested against a fake.
class IFileOperations {
public:
    virtual ~IFileOperations() = default;

    /// Creates an empty file; never truncates an existing one.
    virtual Result<std::filesystem::path> createFile(const std::filesystem::path& dir,
                                                     const std::string& name) = 0;
    virtual Result<std::filesystem::path> createDirectory(const std::filesystem::path& dir,
                                                          const std::string& name) = 0;
    /// Renames within the same directory; never replaces an existing item.
    virtual Result<std::filesystem::path> rename(const std::filesystem::path& p,
                                                 const std::string& newName) = 0;

    /// Copies each source into `destDir`, recursively. Symlinks are copied
    /// as links.
    virtual OperationReport copy(const std::vector<std::filesystem::path>& sources,
                                 const std::filesystem::path& destDir,
                                 const OperationContext& ctx) = 0;
    /// Moves each source into `destDir`: a rename when possible, otherwise a
    /// copy followed by removal of the source.
    virtual OperationReport move(const std::vector<std::filesystem::path>& sources,
                                 const std::filesystem::path& destDir,
                                 const OperationContext& ctx) = 0;
    /// Deletes permanently. Symlinks are removed, not followed. Protected
    /// locations are refused.
    virtual OperationReport remove(const std::vector<std::filesystem::path>& sources,
                                   const OperationContext& ctx) = 0;
};

class FileOperations final : public IFileOperations {
public:
    /// Bytes copied between two progress reports and cancellation checks.
    static constexpr std::size_t kChunkSize = std::size_t{1} << 20;

    Result<std::filesystem::path> createFile(const std::filesystem::path& dir,
                                             const std::string& name) override;
    Result<std::filesystem::path> createDirectory(const std::filesystem::path& dir,
                                                  const std::string& name) override;
    Result<std::filesystem::path> rename(const std::filesystem::path& p,
                                         const std::string& newName) override;
    OperationReport copy(const std::vector<std::filesystem::path>& sources,
                         const std::filesystem::path& destDir,
                         const OperationContext& ctx) override;
    OperationReport move(const std::vector<std::filesystem::path>& sources,
                         const std::filesystem::path& destDir,
                         const OperationContext& ctx) override;
    OperationReport remove(const std::vector<std::filesystem::path>& sources,
                           const OperationContext& ctx) override;

    /// A single path component: non-empty, not "." or "..", without '/' or
    /// NUL, at most 255 bytes.
    static bool isValidName(std::string_view name);

    /// Locations that must never be deleted or trashed: "/", the direct
    /// children of "/" and the home directory.
    static bool isProtectedPath(const std::filesystem::path& p);

    /// `p` when nothing exists there, otherwise the first free numbered
    /// variant: "a.txt" -> "a (1).txt", "a (2).txt", ...
    static std::filesystem::path uniquePath(const std::filesystem::path& p);
};

} // namespace fm
