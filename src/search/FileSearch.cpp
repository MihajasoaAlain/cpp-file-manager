#include "search/FileSearch.hpp"

#include <algorithm>
#include <cctype>

namespace fs = std::filesystem;

namespace fm {

namespace {

char lower(char c) { return static_cast<char>(std::tolower(static_cast<unsigned char>(c))); }

std::string toLower(std::string_view s) {
    std::string out(s);
    std::transform(out.begin(), out.end(), out.begin(), lower);
    return out;
}

bool sameChar(char a, char b, bool caseSensitive) {
    return caseSensitive ? a == b : lower(a) == lower(b);
}

/// Glob match with '*' (any run of characters) and '?' (exactly one).
/// Iterative with a single backtrack point, so the cost is at most
/// O(name * pattern) whatever the number of stars.
bool globMatch(std::string_view name, std::string_view pattern, bool caseSensitive) {
    std::size_t n = 0, p = 0;
    std::size_t starPattern = std::string_view::npos, starName = 0;
    while (n < name.size()) {
        if (p < pattern.size() &&
            (pattern[p] == '?' || (pattern[p] != '*' && sameChar(pattern[p], name[n], caseSensitive)))) {
            ++n;
            ++p;
        } else if (p < pattern.size() && pattern[p] == '*') {
            starPattern = p++;
            starName = n;
        } else if (starPattern != std::string_view::npos) {
            p = starPattern + 1;
            n = ++starName;
        } else {
            return false;
        }
    }
    while (p < pattern.size() && pattern[p] == '*') ++p;
    return p == pattern.size();
}

bool containsNoCase(std::string_view haystack, std::string_view needle) {
    return std::search(haystack.begin(), haystack.end(), needle.begin(), needle.end(),
                       [](char a, char b) { return lower(a) == lower(b); }) != haystack.end();
}

/// True when `name` ends with ".<ext>" and has something before the dot.
bool hasExtension(std::string_view lowerName, std::string_view ext) {
    if (lowerName.size() <= ext.size() + 1) return false;
    const std::size_t dot = lowerName.size() - ext.size() - 1;
    return lowerName[dot] == '.' && lowerName.substr(dot + 1) == ext;
}

bool isCancelled(const std::atomic<bool>* cancel) {
    return cancel != nullptr && cancel->load(std::memory_order_relaxed);
}

} // namespace

bool FileSearch::matchesName(std::string_view name, std::string_view pattern,
                             bool caseSensitive) {
    if (pattern.empty()) return true;
    if (pattern.find_first_of("*?") != std::string_view::npos) {
        return globMatch(name, pattern, caseSensitive);
    }
    if (caseSensitive) return name.find(pattern) != std::string_view::npos;
    return containsNoCase(name, pattern);
}

bool FileSearch::matches(const FileEntry& entry, const SearchQuery& q) {
    if (!q.includeHidden && entry.isHidden) return false;
    if (q.type == TypeFilter::FilesOnly && entry.isDirectory()) return false;
    if (q.type == TypeFilter::DirectoriesOnly && !entry.isDirectory()) return false;
    if (!matchesName(entry.name, q.namePattern, q.caseSensitive)) return false;

    if (!q.extensions.empty()) {
        if (entry.isDirectory()) return false;
        const std::string name = toLower(entry.name);
        const bool any = std::any_of(q.extensions.begin(), q.extensions.end(),
                                     [&](const std::string& ext) { return hasExtension(name, ext); });
        if (!any) return false;
    }
    return true;
}

std::vector<std::string> FileSearch::parseExtensions(std::string_view text) {
    std::vector<std::string> out;
    auto isSeparator = [](char c) {
        return c == ',' || c == ';' || std::isspace(static_cast<unsigned char>(c)) != 0;
    };

    std::size_t i = 0;
    while (i < text.size()) {
        while (i < text.size() && isSeparator(text[i])) ++i;
        std::size_t end = i;
        while (end < text.size() && !isSeparator(text[end])) ++end;

        std::string_view token = text.substr(i, end - i);
        while (!token.empty() && (token.front() == '*' || token.front() == '.')) {
            token.remove_prefix(1);
        }
        if (!token.empty()) {
            std::string ext = toLower(token);
            if (std::find(out.begin(), out.end(), ext) == out.end()) out.push_back(std::move(ext));
        }
        i = end;
    }
    return out;
}

std::vector<FileEntry> FileSearch::filter(const std::vector<FileEntry>& entries,
                                          const SearchQuery& q) {
    std::vector<FileEntry> out;
    std::copy_if(entries.begin(), entries.end(), std::back_inserter(out),
                 [&](const FileEntry& e) { return matches(e, q); });
    return out;
}

Result<SearchStats> FileSearch::search(const SearchQuery& q, const MatchCallback& onMatch,
                                       const std::atomic<bool>* cancel) const {
    std::error_code ec;
    const fs::file_status rootStatus = fs::status(q.root, ec);
    if (!fs::exists(rootStatus)) {
        return ec && ec != std::errc::no_such_file_or_directory
                   ? makeError(ec, q.root)
                   : makeError(ErrorCode::NotFound, q.root, "No such file or directory");
    }
    if (!fs::is_directory(rootStatus)) {
        return makeError(ErrorCode::NotADirectory, q.root, "Not a directory");
    }

    SearchStats stats;
    // Explicit stack instead of recursive_directory_iterator: it lets one
    // unreadable directory be skipped without ending the whole walk.
    std::vector<fs::path> pending{q.root};
    bool isRoot = true;

    while (!pending.empty()) {
        const fs::path dir = std::move(pending.back());
        pending.pop_back();

        fs::directory_iterator it(dir, ec);
        if (ec) {
            if (isRoot) return makeError(ec, dir);
            ++stats.unreadable;
            continue;
        }
        isRoot = false;

        for (const fs::directory_iterator end; it != end; it.increment(ec)) {
            if (ec) {
                ++stats.unreadable;
                break;
            }
            if (isCancelled(cancel)) {
                stats.cancelled = true;
                return stats;
            }
            ++stats.visited;

            const std::string name = it->path().filename().string();
            if (!q.includeHidden && !name.empty() && name.front() == '.') continue;

            // The name test is cheap; only names that pass are stat'ed.
            if (matchesName(name, q.namePattern, q.caseSensitive)) {
                const FileEntry entry = makeEntry(it->path());
                if (matches(entry, q)) {
                    if (q.maxResults != 0 && stats.matched >= q.maxResults) {
                        stats.truncated = true;
                        return stats;
                    }
                    ++stats.matched;
                    if (onMatch) onMatch(entry);
                }
            }

            if (q.recursive) {
                std::error_code typeError;
                const fs::file_status link = it->symlink_status(typeError);
                // symlink_status does not follow links: a symlinked
                // directory is never entered, so cycles cannot occur.
                if (!typeError && fs::is_directory(link)) pending.push_back(it->path());
            }
        }
    }
    return stats;
}

} // namespace fm
