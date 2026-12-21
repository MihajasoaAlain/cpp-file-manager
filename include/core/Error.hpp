#pragma once

#include <filesystem>
#include <string>
#include <string_view>
#include <system_error>

namespace fm {

/// Categories of failure the engine reports. They are deliberately coarse:
/// the UI only needs to know how to phrase the problem, the detailed system
/// message travels in Error::message.
enum class ErrorCode {
    NotFound,
    PermissionDenied,
    AlreadyExists,
    NotADirectory,
    InvalidArgument,
    Protected, ///< refused on purpose, e.g. deleting "/" or the home directory
    Cancelled,
    IoError,
};

struct Error {
    ErrorCode code = ErrorCode::IoError;
    std::filesystem::path path; ///< the path the failure is about
    std::string message;        ///< human readable detail
};

/// Translates a system error into an Error about `path`.
Error makeError(const std::error_code& ec, const std::filesystem::path& path);

Error makeError(ErrorCode code, const std::filesystem::path& path, std::string message);

/// Short human readable name of an error category.
std::string_view toString(ErrorCode code);

} // namespace fm
