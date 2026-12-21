#include "ThemeManager.hpp"

#include "QtPrinters.hpp"

#include <gtest/gtest.h>

#include <QApplication>
#include <QPalette>

using fm::ThemeManager;

TEST(ThemeManagerTest, ParsesThemeNames) {
    EXPECT_EQ(ThemeManager::fromString("dark", ThemeManager::Theme::Light), ThemeManager::Theme::Dark);
    EXPECT_EQ(ThemeManager::fromString("LIGHT", ThemeManager::Theme::Dark), ThemeManager::Theme::Light);
    EXPECT_EQ(ThemeManager::fromString("", ThemeManager::Theme::Dark), ThemeManager::Theme::Dark);
    EXPECT_EQ(ThemeManager::fromString("solarized", ThemeManager::Theme::Light),
              ThemeManager::Theme::Light);
    EXPECT_EQ(ThemeManager::toString(ThemeManager::Theme::Dark), "dark");
    EXPECT_EQ(ThemeManager::toString(ThemeManager::Theme::Light), "light");
}

// The style sheets live in a Qt resource compiled into a static library;
// without explicit initialisation the linker drops them and the themes
// silently lose all their styling.
TEST(ThemeManagerTest, AppliesStyleSheetFromResources) {
    auto* app = qobject_cast<QApplication*>(QCoreApplication::instance());
    ASSERT_NE(app, nullptr);

    ThemeManager::apply(*app, ThemeManager::Theme::Dark);
    const QString dark = app->styleSheet();
    EXPECT_TRUE(dark.contains("QListWidget#sidebar"));
    EXPECT_LT(app->palette().color(QPalette::Window).lightness(), 100);

    ThemeManager::apply(*app, ThemeManager::Theme::Light);
    const QString light = app->styleSheet();
    EXPECT_TRUE(light.contains("QListWidget#sidebar"));
    EXPECT_NE(dark, light);
    EXPECT_GT(app->palette().color(QPalette::Window).lightness(), 200);

    app->setStyleSheet({});
}
