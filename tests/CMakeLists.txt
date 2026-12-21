find_package(GTest QUIET)
if(NOT GTest_FOUND)
    include(FetchContent)
    FetchContent_Declare(googletest
        GIT_REPOSITORY https://github.com/google/googletest.git
        GIT_TAG v1.15.2)
    set(INSTALL_GTEST OFF CACHE BOOL "" FORCE)
    FetchContent_MakeAvailable(googletest)
endif()
include(GoogleTest)

add_executable(fm_core_tests
    ResultTest.cpp
    NavigationManagerTest.cpp
    FileExplorerTest.cpp
    FileMetadataTest.cpp
    FileOperationsTest.cpp
    TrashTest.cpp
    FileSearchTest.cpp
)
target_link_libraries(fm_core_tests PRIVATE fm_core fm_options GTest::gtest GTest::gtest_main)
gtest_discover_tests(fm_core_tests DISCOVERY_TIMEOUT 60)
