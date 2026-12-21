#pragma once

#include "core/FileExplorer.hpp"

#include <QByteArray>
#include <QSettings>
#include <QString>
#include <QStringList>

namespace fm {

enum class ViewMode { List, Grid };

/// Typed access to the user's preferences. Backed by QSettings: a handful of
/// independent keys do not justify a database.
class Settings {
public:
    /// With an empty `iniFile` the platform's default location is used
    /// (~/.config/cpp-file-manager/cpp-file-manager.conf on Linux).
    explicit Settings(const QString& iniFile = {});

    /// "light", "dark", or empty when the user never chose.
    QString theme() const;
    void setTheme(const QString& theme);

    ViewMode viewMode() const;
    void setViewMode(ViewMode mode);

    bool showHidden() const;
    void setShowHidden(bool show);

    SortKey sortKey() const;
    void setSortKey(SortKey key);
    bool sortAscending() const;
    void setSortAscending(bool ascending);

    QStringList favourites() const;
    void setFavourites(const QStringList& paths);

    QByteArray windowGeometry() const;
    void setWindowGeometry(const QByteArray& geometry);
    QByteArray splitterState() const;
    void setSplitterState(const QByteArray& state);

private:
    QSettings settings_;
};

} // namespace fm
