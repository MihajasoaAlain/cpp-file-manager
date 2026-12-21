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

if(FM_BUILD_TESTS)
    enable_testing()
    add_subdirectory(tests)
endif()
