#pragma once

#if ALPHA_MEGADRIVE || (defined(ALPHA_PS1) && (!__has_include(<expected>) || __cplusplus <= 202002L))
#include <new>
#include <type_traits>

namespace Alpha::Engine {

struct Failure { const char* message; };
constexpr Failure fail(const char* message) noexcept { return {message}; }

template<class T = void> class [[nodiscard]] Result {
    union { T value_; };
    const char* error_;
public:
    constexpr Result() : value_{}, error_{} {}
    constexpr Result(T value) : value_(static_cast<T&&>(value)), error_{} {}
    constexpr Result(const Result&) requires std::is_trivially_copy_constructible_v<T> = default;
    constexpr Result(const Result& other) requires (!std::is_trivially_copy_constructible_v<T> &&
                                                  std::is_copy_constructible_v<T>) : error_(other.error_) {
        if (!error_) ::new (static_cast<void*>(&value_)) T(other.value_);
    }
    constexpr ~Result() requires std::is_trivially_destructible_v<T> = default;
    constexpr ~Result() requires (!std::is_trivially_destructible_v<T>) { if (!error_) value_.~T(); }
    constexpr Result(Failure error) : error_(error.message) {}
    constexpr explicit operator bool() const noexcept { return !error_; }
    constexpr bool has_value() const noexcept { return !error_; }
    constexpr T& operator*() noexcept { return value_; }
    constexpr const T& operator*() const noexcept { return value_; }
    constexpr T* operator->() noexcept { return &value_; }
    constexpr const T* operator->() const noexcept { return &value_; }
    constexpr const char* error() const noexcept { return error_; }
};

template<> class [[nodiscard]] Result<void> {
    const char* error_{};
public:
    constexpr Result() = default;
    constexpr Result(Failure error) : error_(error.message) {}
    constexpr explicit operator bool() const noexcept { return !error_; }
    constexpr bool has_value() const noexcept { return !error_; }
    constexpr const char* error() const noexcept { return error_; }
};
using Status = Result<>;

}
#else
#include <expected>
#include <string>
#include <utility>

namespace Alpha::Engine {

template<class T = void> using Result = std::expected<T, std::string>;
using Status = Result<void>;

inline constexpr std::unexpected<std::string> fail(std::string message) {
    return std::unexpected(std::move(message));
}

}
#endif
