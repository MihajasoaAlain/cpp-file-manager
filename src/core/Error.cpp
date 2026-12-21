#include "core/Error.hpp"

#include <utility>

namespace fm {

namespace {

ErrorCode classify(const std::error_code& ec) {
    if (ec == std::errc::no_such_file_or_directory) return ErrorCode::NotFound;
    if (ec == std::errc::permission_denied || ec == std::errc::operation_not_permitted ||
        ec == std::errc::read_only_file_system) {
        return ErrorCode::PermissionDenied;
    }
    if (ec == std::errc::file_exists || ec == std::errc::directory_not_empty) {
        return ErrorCode::AlreadyExists;
    }
    if (ec == std::errc::not_a_directory) return ErrorCode::NotADirectory;
    if (ec == std::errc::invalid_argument || ec == std::errc::filename_too_long) {
        return ErrorCode::InvalidArgument;
    }
    if (ec == std::errc::operation_canceled) return ErrorCode::Cancelled;
    return ErrorCode::IoError;
}

} // namespace

Error makeError(const std::error_code& ec, const std::filesystem::path& path) {
    return Error{classify(ec), path, ec.message()};
}

Error makeError(ErrorCode code, const std::filesystem::path& path, std::string message) {
    return Error{code, path, std::move(message)};
}

std::string_view toString(ErrorCode code) {
    switch (code) {
    case ErrorCode::NotFound: return "Not found";
    case ErrorCode::PermissionDenied: return "Permission denied";
    case ErrorCode::AlreadyExists: return "Already exists";
    case ErrorCode::NotADirectory: return "Not a directory";
    case ErrorCode::InvalidArgument: return "Invalid argument";
    case ErrorCode::Protected: return "Protected location";
    case ErrorCode::Cancelled: return "Cancelled";
    case ErrorCode::IoError: return "Input/output error";
    }
    return "Unknown error";
}

} // namespace fm
