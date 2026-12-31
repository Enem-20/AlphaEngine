#pragma once

#include <concepts>
#include <cstddef>
#include <limits>
#include <string_view>
#include <type_traits>

namespace Alpha::Engine {

// Append and read positions are independent. N excludes the trailing zero.
template<std::size_t N>
class TextStream {
    char data_[N + 1]{};
    std::size_t size_{}, read_{};
    bool failed_{};

    constexpr TextStream& reject() noexcept {
        failed_ = true;
        return *this;
    }

    static constexpr bool space(char c) noexcept {
        return c == ' ' || (c >= '\t' && c <= '\r');
    }

    constexpr bool skipSpace() noexcept {
        if (failed_) return false;
        while (space(data_[read_])) ++read_;
        failed_ = eof();
        return !failed_;
    }

    template<std::integral T>
    constexpr TextStream& number(T value) noexcept {
        // Promote small integers and take the magnitude in unsigned arithmetic,
        // so the most negative signed value is representable too.
        using U = std::make_unsigned_t<decltype(+value)>;
        const bool negative = value < 0;
        U magnitude = negative ? U{} - U(value) : U(value);
        char digits[std::numeric_limits<T>::digits10 + 2];
        auto first = sizeof(digits);
        do {
            // Reuse the quotient to avoid a second division helper on 68000.
            const U next = magnitude / 10;
            digits[--first] = char('0' + (magnitude - next * 10));
            magnitude = next;
        } while (magnitude);
        if (negative) digits[--first] = '-';
        return *this << std::string_view(digits + first, sizeof(digits) - first);
    }

    template<std::integral T>
    constexpr TextStream& parse(T& value) noexcept {
        auto pos = read_;
        const bool negative = data_[pos] == '-';
        if (negative && !std::is_signed_v<T>) return reject();
        if (negative || data_[pos] == '+') ++pos;
        if (data_[pos] < '0' || data_[pos] > '9') return reject();

        using U = std::make_unsigned_t<decltype(+value)>;
        const U limit = U(std::numeric_limits<T>::max()) + U(negative);
        U magnitude{};
        do {
            const U digit = data_[pos++] - '0';
            if (magnitude > limit / 10 || (magnitude == limit / 10 && digit > limit % 10))
                return reject();
            magnitude = magnitude * 10 + digit;
        } while (data_[pos] >= '0' && data_[pos] <= '9');
        value = T(negative ? U{} - magnitude : magnitude);
        read_ = pos;
        return *this;
    }

public:
    constexpr TextStream() noexcept = default;
    constexpr explicit TextStream(std::string_view text) noexcept { *this << text; }
    constexpr explicit TextStream(const char* text) noexcept { *this << text; }

    static constexpr std::size_t capacity() noexcept { return N; }
    constexpr std::size_t size() const noexcept { return size_; }
    constexpr std::string_view view() const noexcept { return {data_, size_}; }
    constexpr const char* c_str() const noexcept { return data_; }
    constexpr bool good() const noexcept { return !failed_; }
    constexpr bool fail() const noexcept { return failed_; }
    constexpr bool eof() const noexcept { return read_ == size_; }
    constexpr explicit operator bool() const noexcept { return good(); }

    constexpr void clear() noexcept {
        data_[0] = '\0';
        size_ = read_ = 0;
        failed_ = false;
    }

    constexpr TextStream& operator<<(std::string_view text) noexcept {
        if (failed_ || text.size() > N - size_) return reject();
        for (std::size_t i = 0; i < text.size(); ++i) data_[size_ + i] = text.data()[i];
        size_ += text.size();
        data_[size_] = '\0';
        return *this;
    }
    constexpr TextStream& operator<<(const char* text) noexcept {
        return failed_ || !text ? reject() : *this << std::string_view(text);
    }
    template<std::integral T>
    constexpr TextStream& operator<<(T value) noexcept {
        if (failed_) return *this;
        if constexpr (std::same_as<T, char>) return *this << std::string_view(&value, 1);
        else if constexpr (std::same_as<T, bool>) return *this << (value ? '1' : '0');
        else return number(value);
    }

    constexpr TextStream& operator>>(std::string_view& token) noexcept {
        if (!skipSpace()) return *this;
        const auto first = read_;
        while (!eof() && !space(data_[read_])) ++read_;
        token = {data_ + first, read_ - first};
        return *this;
    }
    template<std::integral T> requires (!std::is_const_v<T>)
    constexpr TextStream& operator>>(T& value) noexcept {
        if (!skipSpace()) return *this;
        if constexpr (std::same_as<std::remove_cv_t<T>, char>) value = data_[read_++];
        else return parse(value);
        return *this;
    }
};

}
