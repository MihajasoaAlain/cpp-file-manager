#include "FileManagerWindow.hpp"
#include "QtPath.hpp"
#include "Settings.hpp"
#include "ThemeManager.hpp"
#include "core/FileExplorer.hpp"
#include "operations/FileOperations.hpp"
#include "operations/Trash.hpp"

#include <QApplication>
#include <QCommandLineParser>

#include <memory>

int main(int argc, char* argv[]) {
    QApplication app(argc, argv);
    QApplication::setApplicationName(QStringLiteral("cpp-file-manager"));
    QApplication::setApplicationDisplayName(QStringLiteral("File Manager"));
    QApplication::setApplicationVersion(QStringLiteral("0.1.0"));
    QApplication::setDesktopFileName(QStringLiteral("cpp-file-manager"));

    QCommandLineParser parser;
    parser.setApplicationDescription(QStringLiteral("A modern file manager for Linux."));
    parser.addHelpOption();
    parser.addVersionOption();
    parser.addPositionalArgument(QStringLiteral("path"),
                                 QStringLiteral("Folder to open (default: home directory)."),
                                 QStringLiteral("[path]"));
    parser.process(app);

    auto settings = std::make_unique<fm::Settings>();
    fm::ThemeManager::apply(
        app, fm::ThemeManager::fromString(settings->theme(), fm::ThemeManager::systemDefault()));

    // Composition root: the only place that knows the concrete engine classes.
    fm::FileManagerWindow window(std::make_shared<fm::FileExplorer>(),
                                 std::make_shared<fm::FileOperations>(),
                                 std::make_shared<fm::Trash>(), std::move(settings));

    const QStringList arguments = parser.positionalArguments();
    const std::filesystem::path home = fm::FileExplorer::homeDirectory();
    if (arguments.isEmpty() || !window.navigateTo(fm::toPath(arguments.first()))) {
        window.navigateTo(home);
    }
    window.show();
    return QApplication::exec();
}
