#pragma once

#include <cstddef>
#include <filesystem>
#include <optional>
#include <vector>

namespace fm {

/// Browser-style navigation history: a current location plus back and
/// forward stacks. It never touches the filesystem, which keeps it trivially
/// testable; whether a location still exists is the caller's concern.
class NavigationManager {
public:
    /// Oldest entries are dropped once the back history exceeds this size.
    static constexpr std::size_t kMaxHistory = 100;

    /// Makes `p` the current location. The previous location is pushed onto
    /// the back history and the forward history is discarded. Navigating to
    /// the current location is a no-op.
    void navigateTo(const std::filesystem::path& p);

    bool canGoBack() const { return !back_.empty(); }
    bool canGoForward() const { return !forward_.empty(); }

    /// Steps back and returns the new current location, or nullopt when
    /// there is nowhere to go.
    std::optional<std::filesystem::path> back();
    std::optional<std::filesystem::path> forward();

    /// Empty until the first navigateTo().
    const std::filesystem::path& current() const { return current_; }

    /// Oldest first; the last element is where back() would lead.
    const std::vector<std::filesystem::path>& backHistory() const { return back_; }
    const std::vector<std::filesystem::path>& forwardHistory() const { return forward_; }

    void clear();

private:
    std::filesystem::path current_;
    std::vector<std::filesystem::path> back_;
    std::vector<std::filesystem::path> forward_;
};

} // namespace fm
