#include "ThemeManager.hpp"

#include <QApplication>
#include <QColor>
#include <QFile>
#include <QGuiApplication>
#include <QPalette>
#include <QStyleFactory>
#include <QStyleHints>

// Q_INIT_RESOURCE must be used outside of any namespace.
static void initThemeResources() {
    // The .qrc is compiled into the fm_ui static library. Nothing references
    // its registration object, so the linker would discard it; this call
    // keeps it and registers the files.
    Q_INIT_RESOURCE(resources);
}

namespace fm {

namespace {

struct Colours {
    QColor window, base, alternate, text, muted, button, highlight, highlightedText, link;
};

Colours coloursFor(ThemeManager::Theme theme) {
    if (theme == ThemeManager::Theme::Dark) {
        return {QColor("#1e1f24"), QColor("#1b1c20"), QColor("#22242a"), QColor("#e6e7ea"),
                QColor("#8b919c"), QColor("#2a2c33"), QColor("#3d6fd6"), QColor("#ffffff"),
                QColor("#6ea4ff")};
    }
    return {QColor("#f5f6f8"), QColor("#ffffff"), QColor("#f7f8fa"), QColor("#1f2328"),
            QColor("#6b7280"), QColor("#ffffff"), QColor("#2563eb"), QColor("#ffffff"),
            QColor("#1d4ed8")};
}

} // namespace

void ThemeManager::apply(QApplication& app, Theme theme) {
    initThemeResources();
    // Fusion renders the same on every desktop and honours palettes fully,
    // which the native styles do not.
    app.setStyle(QStyleFactory::create(QStringLiteral("Fusion")));

    const Colours c = coloursFor(theme);
    QPalette palette;
    palette.setColor(QPalette::Window, c.window);
    palette.setColor(QPalette::WindowText, c.text);
    palette.setColor(QPalette::Base, c.base);
    palette.setColor(QPalette::AlternateBase, c.alternate);
    palette.setColor(QPalette::Text, c.text);
    palette.setColor(QPalette::PlaceholderText, c.muted);
    palette.setColor(QPalette::Button, c.button);
    palette.setColor(QPalette::ButtonText, c.text);
    palette.setColor(QPalette::ToolTipBase, c.button);
    palette.setColor(QPalette::ToolTipText, c.text);
    palette.setColor(QPalette::Highlight, c.highlight);
    palette.setColor(QPalette::HighlightedText, c.highlightedText);
    palette.setColor(QPalette::Link, c.link);
    palette.setColor(QPalette::Disabled, QPalette::Text, c.muted);
    palette.setColor(QPalette::Disabled, QPalette::WindowText, c.muted);
    palette.setColor(QPalette::Disabled, QPalette::ButtonText, c.muted);
    app.setPalette(palette);

    QFile sheet(theme == Theme::Dark ? QStringLiteral(":/themes/dark.qss")
                                     : QStringLiteral(":/themes/light.qss"));
    if (sheet.open(QIODevice::ReadOnly | QIODevice::Text)) {
        app.setStyleSheet(QString::fromUtf8(sheet.readAll()));
    }
}

ThemeManager::Theme ThemeManager::fromString(const QString& name, Theme fallback) {
    if (name.compare(QLatin1String("dark"), Qt::CaseInsensitive) == 0) return Theme::Dark;
    if (name.compare(QLatin1String("light"), Qt::CaseInsensitive) == 0) return Theme::Light;
    return fallback;
}

QString ThemeManager::toString(Theme theme) {
    return theme == Theme::Dark ? QStringLiteral("dark") : QStringLiteral("light");
}

ThemeManager::Theme ThemeManager::systemDefault() {
#if QT_VERSION >= QT_VERSION_CHECK(6, 5, 0)
    if (QGuiApplication::styleHints()->colorScheme() == Qt::ColorScheme::Dark) return Theme::Dark;
#endif
    return Theme::Light;
}

} // namespace fm
