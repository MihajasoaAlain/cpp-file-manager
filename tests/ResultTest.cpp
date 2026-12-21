#include "core/Error.hpp"
#include "core/Result.hpp"

#include <gtest/gtest.h>

#include <string>
#include <system_error>

using fm::ErrorCode;

TEST(ResultTest, HoldsValue) {
    fm::Result<int> r(42);
    ASSERT_TRUE(r.ok());
    EXPECT_TRUE(static_cast<bool>(r));
    EXPECT_EQ(r.value(), 42);
}

TEST(ResultTest, HoldsError) {
    fm::Result<int> r(fm::makeError(ErrorCode::NotFound, "/x", "m"));
    ASSERT_FALSE(r.ok());
    EXPECT_EQ(r.error().code, ErrorCode::NotFound);
    EXPECT_EQ(r.error().path, "/x");
    EXPECT_EQ(r.error().message, "m");
}

TEST(ResultTest, MovesValueOut) {
    fm::Result<std::string> r(std::string("hello"));
    std::string s = std::move(r).value();
    EXPECT_EQ(s, "hello");
}

TEST(ErrorTest, MapsSystemErrors) {
    const std::filesystem::path p = "/some/path";
    auto map = [&](std::errc e) { return fm::makeError(std::make_error_code(e), p).code; };
    EXPECT_EQ(map(std::errc::permission_denied), ErrorCode::PermissionDenied);
    EXPECT_EQ(map(std::errc::operation_not_permitted), ErrorCode::PermissionDenied);
    EXPECT_EQ(map(std::errc::no_such_file_or_directory), ErrorCode::NotFound);
    EXPECT_EQ(map(std::errc::file_exists), ErrorCode::AlreadyExists);
    EXPECT_EQ(map(std::errc::not_a_directory), ErrorCode::NotADirectory);
    EXPECT_EQ(map(std::errc::no_space_on_device), ErrorCode::IoError);
}

TEST(ErrorTest, KeepsPathAndSystemMessage) {
    const auto e = fm::makeError(std::make_error_code(std::errc::permission_denied), "/p");
    EXPECT_EQ(e.path, "/p");
    EXPECT_FALSE(e.message.empty());
}

TEST(ErrorTest, NamesEveryCode) {
    EXPECT_EQ(fm::toString(ErrorCode::NotFound), "Not found");
    EXPECT_EQ(fm::toString(ErrorCode::PermissionDenied), "Permission denied");
    EXPECT_EQ(fm::toString(ErrorCode::Protected), "Protected location");
}
