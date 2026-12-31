#pragma once

#include <charconv>

#if defined(__ANDROID__) && defined(_LIBCPP_VERSION)
#include <cerrno>
#include <cstdlib>
#include <limits>
#include <string>
#include <type_traits>
#include <utility>
#endif

namespace Alpha::Json::detail {
#if defined(__ANDROID__) && defined(_LIBCPP_VERSION)
// Bionic uses a decimal point in every locale. NDK r27's libc++ only
// implements integer from_chars, so use Bionic for missing decimal overloads.
template<class T>
std::from_chars_result from_chars(const char* first, const char* last, T& number) {
    if constexpr (requires { std::from_chars(first, last, number); }) {
        return std::from_chars(first, last, number);
    } else {
        static_assert(std::is_same_v<T, float> || std::is_same_v<T, double>);
        const auto* digits = first;
        if (digits != last && *digits == '-') ++digits;
        if (digits == last || (*digits != '.' && (*digits < '0' || *digits > '9')))
            return {first, std::errc::invalid_argument};
        // strtod also accepts hexadecimal literals. Keep the decimal prefix.
        if (*digits == '0' && last - digits > 1 && (digits[1] == 'x' || digits[1] == 'X'))
            last = digits + 1;

        // Inputs can be slices of longer strings with no trailing NUL.
        const auto size = std::size_t(last - first);
        char local[64];
        std::string large;
        const char* token;
        if (size < sizeof local) {
            std::char_traits<char>::copy(local, first, size);
            local[size] = '\0';
            token = local;
        } else {
            large.assign(first, size);
            token = large.c_str();
        }
        char* end;
        const int saved = std::exchange(errno, 0);
        T value;
        if constexpr (std::is_same_v<T, float>) value = std::strtof(token, &end);
        else value = std::strtod(token, &end);
        const int error = std::exchange(errno, saved);
        if (end == token) return {first, std::errc::invalid_argument};
        const auto* next = first + (end - token);
        constexpr auto limit = std::numeric_limits<T>::max();
        if (value < -limit || value > limit || (value == 0 && error == ERANGE))
            return {next, std::errc::result_out_of_range};
        number = value;
        return {next, {}};
    }
}
#else
using std::from_chars;
#endif
}
