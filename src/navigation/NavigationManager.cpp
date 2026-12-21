#include "navigation/NavigationManager.hpp"

#include <utility>

namespace fm {

void NavigationManager::navigateTo(const std::filesystem::path& p) {
    if (p == current_) return;
    if (!current_.empty()) {
        back_.push_back(std::move(current_));
        if (back_.size() > kMaxHistory) {
            back_.erase(back_.begin(),
                        back_.begin() + static_cast<std::ptrdiff_t>(back_.size() - kMaxHistory));
        }
    }
    current_ = p;
    forward_.clear();
}

std::optional<std::filesystem::path> NavigationManager::back() {
    if (back_.empty()) return std::nullopt;
    forward_.push_back(std::move(current_));
    current_ = std::move(back_.back());
    back_.pop_back();
    return current_;
}

std::optional<std::filesystem::path> NavigationManager::forward() {
    if (forward_.empty()) return std::nullopt;
    back_.push_back(std::move(current_));
    current_ = std::move(forward_.back());
    forward_.pop_back();
    return current_;
}

void NavigationManager::clear() {
    current_.clear();
    back_.clear();
    forward_.clear();
}

} // namespace fm
