#include <gtest/gtest.h>

#include <QApplication>
#include <QStandardPaths>

// Qt widgets need a QApplication. The offscreen platform lets the tests run
// without a display server (CI, SSH sessions).
int main(int argc, char** argv) {
    if (qEnvironmentVariableIsEmpty("QT_QPA_PLATFORM")) qputenv("QT_QPA_PLATFORM", "offscreen");
    QStandardPaths::setTestModeEnabled(true);
    QApplication app(argc, argv);
    ::testing::InitGoogleTest(&argc, argv);
    return RUN_ALL_TESTS();
}
