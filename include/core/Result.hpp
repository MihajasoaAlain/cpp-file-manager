#pragma once

#include "core/Error.hpp"

#include <cassert>
#include <utility>
#include <variant>

namespace fm {

/// Either a value or an Error. The engine returns this instead of throwing so
/// that failures (missing files, denied permissions) are ordinary values that
/// can cross thread boundaries and be shown to the user.
template <typename T>
class [[nodiscard]] Result {
public:
    Result(T value) : data_(std::in_place_index<0>, std::move(value)) {}
    Result(Error error) : data_(std::in_place_index<1>, std::move(error)) {}

    bool ok() const { return data_.index() == 0; }
    explicit operator bool() const { return ok(); }

    const T& value() const& {
        assert(ok());
        return std::get<0>(data_);
    }
    T& value() & {
        assert(ok());
        return std::get<0>(data_);
    }
    T&& value() && {
        assert(ok());
        return std::get<0>(std::move(data_));
    }

    const Error& error() const {
        assert(!ok());
        return std::get<1>(data_);
    }

private:
    std::variant<T, Error> data_;
};

} // namespace fm
