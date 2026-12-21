#pragma once

#include <QFile>
#include <QString>

#include <filesystem>

namespace fm {

/// Converts a native path for display. File names that are not valid UTF-8
/// are shown with replacement characters, so the engine is always given the
/// original std::filesystem::path, never a string that went through QString.
inline QString toQString(const std::filesystem::path& p) {
    return QFile::decodeName(QByteArray::fromStdString(p.native()));
}

/// Converts text typed or received by the UI into a native path.
inline std::filesystem::path toPath(const QString& s) {
    return std::filesystem::path(QFile::encodeName(s).toStdString());
}

} // namespace fm
