#include "navigation/NavigationManager.hpp"

#include <gtest/gtest.h>

#include <string>

using fm::NavigationManager;

TEST(NavigationManagerTest, StartsEmpty) {
    NavigationManager nav;
    EXPECT_TRUE(nav.current().empty());
    EXPECT_FALSE(nav.canGoBack());
    EXPECT_FALSE(nav.canGoForward());
    EXPECT_EQ(nav.back(), std::nullopt);
    EXPECT_EQ(nav.forward(), std::nullopt);
}

TEST(NavigationManagerTest, FirstNavigationCreatesNoHistory) {
    NavigationManager nav;
    nav.navigateTo("/a");
    EXPECT_EQ(nav.current(), "/a");
    EXPECT_FALSE(nav.canGoBack());
}

TEST(NavigationManagerTest, GoesBackThroughVisitedLocations) {
    NavigationManager nav;
    nav.navigateTo("/a");
    nav.navigateTo("/b");
    nav.navigateTo("/c");

    EXPECT_EQ(nav.back(), std::filesystem::path("/b"));
    EXPECT_EQ(nav.current(), "/b");
    EXPECT_EQ(nav.back(), std::filesystem::path("/a"));
    EXPECT_EQ(nav.back(), std::nullopt);
    EXPECT_EQ(nav.current(), "/a");
}

TEST(NavigationManagerTest, ForwardRestoresWhatBackLeft) {
    NavigationManager nav;
    nav.navigateTo("/a");
    nav.navigateTo("/b");
    nav.navigateTo("/c");
    nav.back();
    nav.back();

    EXPECT_TRUE(nav.canGoForward());
    EXPECT_EQ(nav.forward(), std::filesystem::path("/b"));
    EXPECT_EQ(nav.forward(), std::filesystem::path("/c"));
    EXPECT_EQ(nav.forward(), std::nullopt);
    EXPECT_EQ(nav.current(), "/c");
}

TEST(NavigationManagerTest, NavigatingAfterBackDiscardsForwardHistory) {
    NavigationManager nav;
    nav.navigateTo("/a");
    nav.navigateTo("/b");
    nav.back();
    nav.navigateTo("/c");

    EXPECT_FALSE(nav.canGoForward());
    EXPECT_EQ(nav.back(), std::filesystem::path("/a"));
}

TEST(NavigationManagerTest, NavigatingToCurrentLocationAddsNothing) {
    NavigationManager nav;
    nav.navigateTo("/a");
    nav.navigateTo("/b");
    nav.back();
    nav.navigateTo("/a");

    EXPECT_FALSE(nav.canGoBack());
    EXPECT_TRUE(nav.canGoForward()) << "a no-op must not discard forward history";
}

TEST(NavigationManagerTest, CapsBackHistory) {
    NavigationManager nav;
    for (int i = 0; i < 250; ++i) {
        nav.navigateTo("/dir" + std::to_string(i));
    }
    EXPECT_EQ(nav.backHistory().size(), NavigationManager::kMaxHistory);
    EXPECT_EQ(nav.backHistory().back(), "/dir248");
    EXPECT_EQ(nav.backHistory().front(), "/dir149");
}

TEST(NavigationManagerTest, ClearForgetsEverything) {
    NavigationManager nav;
    nav.navigateTo("/a");
    nav.navigateTo("/b");
    nav.clear();
    EXPECT_TRUE(nav.current().empty());
    EXPECT_FALSE(nav.canGoBack());
    EXPECT_FALSE(nav.canGoForward());
}
