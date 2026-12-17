#pragma once

#include <Alpha/Engine/FixedArchive.hpp>
#include <Alpha/Engine/Shared.hpp>
#include <cstdint>
#include <cstring>
#include <initializer_list>
#if ALPHA_PS1
#include <Alpha/Engine/GameLimits.hpp>
#include <new>
#endif

namespace Alpha::Engine::packed {

template<unsigned N>
class Text {
    static_assert(N > 1 && N <= 255);
    char bytes_[N]{};
    std::uint8_t size_{};
public:
    using value_type = char;
    static constexpr unsigned fixed_capacity = N - 1;
    constexpr Text() noexcept = default;
    constexpr Text(const char* text) noexcept {
        if (!text) {
            size_ = N;
            return;
        }
        while (size_ < N && text[size_]) {
            bytes_[size_] = text[size_];
            ++size_;
        }
    }
    Text(detail::SharedKey text) noexcept {
        if (text.size() >= N || (text.size() && !text.data())) size_ = N;
        else {
            size_ = static_cast<std::uint8_t>(text.size());
            if (size_) std::memcpy(bytes_, text.data(), size_);
        }
    }
    Text(const detail::SharedValue& text) noexcept : Text(detail::SharedKey(text)) {}
    bool valid() const noexcept { return size_ < N && !bytes_[size_] && std::strlen(bytes_) == size_; }
    const char* c_str() const noexcept { return size_ < N ? bytes_ : ""; }
    const char* data() const noexcept { return c_str(); }
    unsigned size() const noexcept { return size_; }
    unsigned max_size() const noexcept { return fixed_capacity; }
    bool empty() const noexcept { return !size_; }
    void clear() noexcept { size_ = 0; bytes_[0] = 0; }
    void resize(unsigned n) noexcept {
        if (n < N) bytes_[n] = 0;
        size_ = n < N ? n : N;
    }
    char& operator[](unsigned i) noexcept { return bytes_[i]; }
    const char& operator[](unsigned i) const noexcept { return bytes_[i]; }
    operator detail::SharedKey() const noexcept { return {c_str(), size_ < N ? size_ : 0u}; }
    bool operator==(detail::SharedKey text) const noexcept {
        return size_ == text.size() && size_ < N && (!size_ || !std::memcmp(bytes_, text.data(), size_));
    }
    bool operator==(const char* text) const noexcept { return text && *this == detail::SharedKey(text); }
    bool operator==(const detail::SharedValue& text) const noexcept { return *this == detail::SharedKey(text); }
    bool operator==(const Text& other) const noexcept { return *this == detail::SharedKey(other); }
};

#if ALPHA_PS1
template<class T, unsigned N>
struct InlineStorage {
    T values[N]{};
    unsigned count{};
    unsigned size() const noexcept { return count; }
    T* data() noexcept { return values; }
    const T* data() const noexcept { return values; }
    bool resize(unsigned n) {
        while (count < n) values[count++] = {};
        while (count > n) values[--count] = {};
        return true;
    }
};

template<class T, unsigned N>
class PoolStorage {
    static_assert(std::is_trivially_copyable_v<T>);
    static constexpr unsigned capacity = GameLimits::resources > N ? GameLimits::resources : N;
    inline static unsigned char occupied_[capacity]{};
    unsigned start_{}, count{}, reserved_{};

    static T* values() {
        alignas(T) static unsigned char space[capacity * sizeof(T)];
        static T* items = ::new (space) T[capacity];
        return items;
    }
    void mark(bool used) noexcept {
        if (reserved_) std::memset(occupied_ + start_, used, reserved_);
    }
public:
    constexpr PoolStorage() = default;
    constexpr ~PoolStorage() { if (reserved_) mark(false); }
    PoolStorage(PoolStorage&& other) noexcept : start_(other.start_), count(other.count), reserved_(other.reserved_) {
        other.start_ = other.count = other.reserved_ = 0;
    }
    PoolStorage& operator=(PoolStorage&& other) noexcept {
        if (this != &other) {
            mark(false);
            start_ = other.start_;
            count = other.count;
            reserved_ = other.reserved_;
            other.start_ = other.count = other.reserved_ = 0;
        }
        return *this;
    }
    PoolStorage(const PoolStorage& other) { *this = other; }
    PoolStorage& operator=(const PoolStorage& other) {
        if (this != &other) {
            if (!other.valid() || !resize(other.count)) {
                mark(false);
                count = reserved_ = 0;
                start_ = capacity;
            } else if (count) std::memcpy(data(), other.data(), count * sizeof(T));
        }
        return *this;
    }
    bool valid() const noexcept { return start_ < capacity; }
    unsigned size() const noexcept { return count; }
    T* data() noexcept { return values() + start_; }
    const T* data() const noexcept { return values() + start_; }

    unsigned allocated() const noexcept { return reserved_; }
    bool reserve(unsigned n) {
        if (n > N || reserved_ > N || start_ > capacity - reserved_) return false;
        if (n <= reserved_) return true;
        if (reserved_ && start_ <= capacity - n) {
            unsigned end = reserved_;
            while (end < n && !occupied_[start_ + end]) ++end;
            if (end == n) {
                std::memset(occupied_ + start_ + reserved_, 1, n - reserved_);
                reserved_ = n;
                return true;
            }
        }
        mark(false);
        unsigned run{};
        for (unsigned i = 0; i < capacity; ++i) {
            run = occupied_[i] ? 0 : run + 1;
            if (run < n) continue;
            const unsigned first = i + 1 - n;
            if (count && first != start_) std::memmove(values() + first, data(), count * sizeof(T));
            start_ = first;
            reserved_ = n;
            mark(true);
            return true;
        }
        mark(true);
        return false;
    }
    bool resize(unsigned n) {
        if (!n) {
            mark(false);
            start_ = count = reserved_ = 0;
            return true;
        }
        if (!reserve(n)) return false;
        if (n < count) {
            std::memset(occupied_ + start_ + n, 0, reserved_ - n);
            reserved_ = count = n;
        }
        while (count < n) data()[count++] = {};
        return true;
    }
};

template<class T, unsigned N, bool pooled = false>
class List {
    std::conditional_t<pooled, PoolStorage<T, N>, InlineStorage<T, N>> storage_;
    bool overflow_{};
public:
    using value_type = T;
    static constexpr unsigned fixed_capacity = N;

    constexpr List() = default;
    List(std::initializer_list<T> items) { assign(items.begin(), items.end()); }
    bool valid() const noexcept {
        if constexpr (pooled) if (!storage_.valid()) return false;
        return !overflow_;
    }
    unsigned size() const noexcept { return storage_.size(); }
    unsigned max_size() const noexcept { return N; }
    bool empty() const noexcept { return !size(); }
    T* data() noexcept { return storage_.data(); }
    const T* data() const noexcept { return storage_.data(); }
    T* begin() noexcept { return data(); }
    T* end() noexcept { return data() + size(); }
    const T* begin() const noexcept { return data(); }
    const T* end() const noexcept { return data() + size(); }
    T& operator[](unsigned i) noexcept { return data()[i]; }
    const T& operator[](unsigned i) const noexcept { return data()[i]; }
    T& front() noexcept { return data()[0]; }
    const T& front() const noexcept { return data()[0]; }
    T& back() noexcept { return data()[size()-1]; }
    const T& back() const noexcept { return data()[size()-1]; }
    void clear() noexcept { storage_.resize(0); overflow_ = false; }
    bool resize(unsigned n) {
        if (n > N || !storage_.resize(n)) return false;
        overflow_ = false;
        return true;
    }
    unsigned capacity() const noexcept {
        if constexpr (pooled) return storage_.allocated();
        else return N;
    }
    void reserve(unsigned n) {
        if (n > N) overflow_ = true;
        else if constexpr (pooled) if (!storage_.reserve(n)) overflow_ = true;
    }
    T* insert(const T* position, std::initializer_list<T> items) {
        const unsigned before = size(), offset = unsigned(position - data());
        if (!items.size()) return data() + offset;
        if (offset > before || items.size() > N - before || !storage_.resize(before + items.size())) {
            overflow_ = true;
            return end();
        }
        for (auto i = before; i > offset; --i) data()[i - 1 + items.size()] = static_cast<T&&>(data()[i - 1]);
        auto* out = data() + offset;
        for (const auto& value : items) *out++ = value;
        return data() + offset;
    }
    bool try_push_back(T value) {
        if (size() == N || !storage_.resize(size() + 1)) return false;
        back() = static_cast<T&&>(value);
        return true;
    }
    void push_back(const T& value) { if (!try_push_back(value)) overflow_ = true; }
    template<class... Args> void emplace_back(Args&&... args) { push_back(T{static_cast<Args&&>(args)...}); }
    template<class It> void assign(It first, It last) {
        clear();
        for (; first != last; ++first) push_back(*first);
    }
    bool operator==(const List& other) const noexcept {
        if (size() != other.size()) return false;
        for (unsigned i = 0; i < size(); ++i) if ((*this)[i] != other[i]) return false;
        return true;
    }
};

#if !__has_include(<array>)
struct Numbers {
    using value_type = float;
    float values[4]{};
    constexpr unsigned size() const noexcept { return 4; }
    float& operator[](unsigned i) noexcept { return values[i]; }
    float operator[](unsigned i) const noexcept { return values[i]; }
    float* begin() noexcept { return values; }
    float* end() noexcept { return values + 4; }
    const float* begin() const noexcept { return values; }
    const float* end() const noexcept { return values + 4; }
    bool operator==(const Numbers&) const = default;
};
#endif

#if !__has_include(<optional>)
template<class T>
class Option {
    T value_{};
    bool present_{};
public:
    using value_type = T;
    constexpr Option() = default;
    constexpr Option(const T& value) : value_(value), present_(true) {}
    explicit operator bool() const noexcept { return present_; }
    bool has_value() const noexcept { return present_; }
    T& operator*() noexcept { return value_; }
    const T& operator*() const noexcept { return value_; }
    T* operator->() noexcept { return &value_; }
    const T* operator->() const noexcept { return &value_; }
    T& emplace() noexcept { present_ = true; return value_ = {}; }
    void reset() noexcept { present_ = false; }
    bool operator==(const Option& other) const {
        return present_ == other.present_ && (!present_ || value_ == other.value_);
    }
};
#endif
#endif

}

namespace Alpha::Engine::fixed_detail {
template<unsigned N> struct Sequence<packed::Text<N>> { static constexpr unsigned tag = 's'; };
#if ALPHA_PS1
template<class T, unsigned N, bool P> struct Sequence<packed::List<T, N, P>> { static constexpr unsigned tag = 'v'; };
#if !__has_include(<array>)
template<> inline constexpr std::size_t arrayExtent<packed::Numbers> = 4;
#endif
#if !__has_include(<optional>)
template<class T> inline constexpr bool optional<packed::Option<T>> = true;
#endif
#endif
}
