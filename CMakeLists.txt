cmake_minimum_required(VERSION 3.21)

project(cpp-file-manager
    VERSION 0.1.0
    DESCRIPTION "A modern Qt 6 file manager for Linux"
    LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

option(FM_BUILD_APP "Build the Qt application" ON)
option(FM_BUILD_TESTS "Build the unit tests" ON)
option(FM_ENABLE_SANITIZERS "Build with AddressSanitizer and UndefinedBehaviorSanitizer" OFF)
option(FM_WARNINGS_AS_ERRORS "Treat compiler warnings as errors" OFF)

# Compiler settings shared by every target of the project.
add_library(fm_options INTERFACE)
target_compile_options(fm_options INTERFACE -Wall -Wextra -Wpedantic)
if(FM_WARNINGS_AS_ERRORS)
    target_compile_options(fm_options INTERFACE -Werror)
endif()
if(FM_ENABLE_SANITIZERS)
    target_compile_options(fm_options INTERFACE
        -fsanitize=address,undefined -fno-omit-frame-pointer)
    target_link_options(fm_options INTERFACE -fsanitize=address,undefined)
endif()

# ---------------------------------------------------------------------------
# fm_core: the engine. Pure C++20, no Qt.
# ---------------------------------------------------------------------------
add_library(fm_core STATIC
    src/core/Error.cpp
    src/core/FileExplorer.cpp
    src/core/FileMetadata.cpp
    src/navigation/NavigationManager.cpp
    src/operations/FileOperations.cpp
    src/operations/Trash.cpp
    src/search/FileSearch.cpp
)
target_include_directories(fm_core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_link_libraries(fm_core PRIVATE fm_options)

# ---------------------------------------------------------------------------
# fm_ui: Qt classes, and the application itself.
# ---------------------------------------------------------------------------
if(FM_BUILD_APP)
    find_package(Qt6 6.4 REQUIRED COMPONENTS Widgets Concurrent)
    if(FM_BUILD_TESTS)
        find_package(Qt6 REQUIRED COMPONENTS Test)
    endif()

    add_library(fm_ui STATIC
        ui/FileListModel.cpp
        ui/FileManagerWindow.cpp
        ui/FileManagerWindowOperations.cpp
        ui/FileManagerWindowSearch.cpp
        ui/FileOperationWorker.cpp
        ui/PropertiesDialog.cpp
        ui/SearchWorker.cpp
        ui/IconProvider.cpp
        ui/Settings.cpp
        ui/ThemeManager.cpp
        ui/resources/resources.qrc
    )
    set_target_properties(fm_ui PROPERTIES AUTOMOC ON AUTORCC ON)
    target_include_directories(fm_ui PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/ui)
    target_link_libraries(fm_ui
        PUBLIC fm_core Qt6::Widgets Qt6::Concurrent
        PRIVATE fm_options)

    add_executable(cpp-file-manager src/main.cpp)
    target_link_libraries(cpp-file-manager PRIVATE fm_ui fm_options)

    include(GNUInstallDirs)
    install(TARGETS cpp-file-manager RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
endif()

if(FM_BUILD_TESTS)
    enable_testing()
    add_subdirectory(tests)
endif()
