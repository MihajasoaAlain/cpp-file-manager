#pragma once

#include <QString>

class QApplication;

namespace fm {

/// Applies the light or dark look: the Fusion style, a matching palette and
/// a style sheet from the resources.
class ThemeManager {
public:
    enum class Theme { Light, Dark };

    static void apply(QApplication& app, Theme theme);

    /// Parses "light" / "dark"; anything else yields `fallback`.
    static Theme fromString(const QString& name, Theme fallback);
    static QString toString(Theme theme);

    /// The desktop's preference, Light when it has none.
    static Theme systemDefault();
};

} // namespace fm
