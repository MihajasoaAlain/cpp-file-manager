#pragma once

#include "core/FileEntry.hpp"
#include "core/Result.hpp"

#include <atomic>
#include <cstddef>
#include <filesystem>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

namespace fm {

enum class TypeFilter { Any, FilesOnly, DirectoriesOnly };

struct SearchQuery {
    std::filesystem::path root;
    /// Matched against the file name only. A pattern containing '*' or '?'
    /// is a glob over the whole name; anything else is a substring. Empty
    /// matches every name.
    std::string namePattern;
    /// Lower-case, without the dot. Empty means any extension. A non-empty
    /// list never matches directories.
    std::vector<std::string> extensions;
    bool recursive = true;
    /// When false, hidden entries are skipped and hidden directories are not
    /// entered.
    bool includeHidden = false;
    bool caseSensitive = false;
    TypeFilter type = TypeFilter::Any;
    std::size_t maxResults = 0; ///< 0 = unlimited
};

struct SearchStats {
    std::size_t matched = 0;
    std::size_t visited = 0;    ///< entries examined
    std::size_t unreadable = 0; ///< directories that could not be opened
    bool cancelled = false;
    bool truncated = false; ///< stopped because maxResults was reached
};

class FileSearch {
public:
    using MatchCallback = std::function<void(const FileEntry&)>;

    /// Walks `q.root` and calls `onMatch` for every matching entry, as it is
    /// found. Symlinked directories are reported but never entered, so link
    /// cycles cannot trap the walk. Unreadable directories are counted and
    /// skipped. Fails only when the root itself cannot be listed.
    Result<SearchStats> search(const SearchQuery& q, const MatchCallback& onMatch,
                               const std::atomic<bool>* cancel = nullptr) const;

    static bool matchesName(std::string_view name, std::string_view pattern, bool caseSensitive);

    /// Whether one entry satisfies every criterion of the query (the root
    /// and `recursive` are not looked at).
    static bool matches(const FileEntry& entry, const SearchQuery& q);

    /// Splits "cpp, .HPP;txt" into {"cpp", "hpp", "txt"}.
    static std::vector<std::string> parseExtensions(std::string_view text);

    /// Applies the query to entries already in memory, e.g. to narrow down
    /// the current listing while the user types.
    static std::vector<FileEntry> filter(const std::vector<FileEntry>& entries,
                                         const SearchQuery& q);
};

} // namespace fm
