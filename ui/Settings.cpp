#include "Settings.hpp"

namespace fm {

namespace {
const char kTheme[] = "appearance/theme";
const char kViewMode[] = "view/mode";
const char kShowHidden[] = "view/showHidden";
const char kSortKey[] = "view/sortKey";
const char kSortAscending[] = "view/sortAscending";
const char kFavourites[] = "sidebar/favourites";
const char kGeometry[] = "window/geometry";
const char kSplitter[] = "window/splitter";
} // namespace

Settings::Settings(const QString& iniFile)
    : settings_(iniFile.isEmpty() ? QSettings(QSettings::IniFormat, QSettings::UserScope,
                                              QStringLiteral("cpp-file-manager"),
                                              QStringLiteral("cpp-file-manager"))
                                        .fileName()
                                  : iniFile,
                QSettings::IniFormat) {}

QString Settings::theme() const { return settings_.value(kTheme).toString(); }
void Settings::setTheme(const QString& theme) { settings_.setValue(kTheme, theme); }

ViewMode Settings::viewMode() const {
    return settings_.value(kViewMode).toString() == QLatin1String("grid") ? ViewMode::Grid
                                                                          : ViewMode::List;
}
void Settings::setViewMode(ViewMode mode) {
    settings_.setValue(kViewMode, mode == ViewMode::Grid ? "grid" : "list");
}

bool Settings::showHidden() const { return settings_.value(kShowHidden, false).toBool(); }
void Settings::setShowHidden(bool show) { settings_.setValue(kShowHidden, show); }

SortKey Settings::sortKey() const {
    const int raw = settings_.value(kSortKey, 0).toInt();
    return raw >= 0 && raw <= static_cast<int>(SortKey::Modified) ? static_cast<SortKey>(raw)
                                                                  : SortKey::Name;
}
void Settings::setSortKey(SortKey key) { settings_.setValue(kSortKey, static_cast<int>(key)); }

bool Settings::sortAscending() const { return settings_.value(kSortAscending, true).toBool(); }
void Settings::setSortAscending(bool ascending) { settings_.setValue(kSortAscending, ascending); }

QStringList Settings::favourites() const { return settings_.value(kFavourites).toStringList(); }
void Settings::setFavourites(const QStringList& paths) { settings_.setValue(kFavourites, paths); }

QByteArray Settings::windowGeometry() const { return settings_.value(kGeometry).toByteArray(); }
void Settings::setWindowGeometry(const QByteArray& geometry) {
    settings_.setValue(kGeometry, geometry);
}

QByteArray Settings::splitterState() const { return settings_.value(kSplitter).toByteArray(); }
void Settings::setSplitterState(const QByteArray& state) { settings_.setValue(kSplitter, state); }

} // namespace fm
