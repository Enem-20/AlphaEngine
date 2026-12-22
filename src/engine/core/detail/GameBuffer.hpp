#pragma once

#if !ALPHA_PS1
#include <cstddef>
#include <cstring>
#include <memory>
#include <new>
#include <type_traits>
#endif

namespace Alpha::Engine::detail {

template<class T, unsigned Capacity>
class GameBuffer {
    static_assert(Capacity);
    T items_[Capacity];
public:
    constexpr bool ensure(unsigned required) const noexcept { return required <= Capacity; }
    T* data() noexcept { return items_; }
    T& operator[](unsigned i) noexcept { return items_[i]; }
    const T& operator[](unsigned i) const noexcept { return items_[i]; }
};

#if !ALPHA_PS1
template<class T>
class GameBuffer<T, 0> {
    static_assert(std::is_trivially_copyable_v<T> && std::is_nothrow_default_constructible_v<T>);
    std::unique_ptr<T[]> items_;
    unsigned capacity_{};
public:
    bool ensure(unsigned required) noexcept {
        if (required <= capacity_) return true;
        constexpr auto limit = std::size_t(-1) / 2 / sizeof(T);
        if (required > limit) return false;
        unsigned capacity = capacity_ ? capacity_ : 16;
        while (capacity < required) {
            if (capacity > ~0u / 2 || capacity > limit / 2) {
                capacity = required;
                break;
            }
            capacity *= 2;
        }
        auto* next = new (std::nothrow) T[capacity];
        if (!next) return false;
        if (capacity_) std::memcpy(next, items_.get(), capacity_ * sizeof(T));
        items_.reset(next);
        capacity_ = capacity;
        return true;
    }
    T* data() noexcept { return items_.get(); }
    T& operator[](unsigned i) noexcept { return items_[i]; }
    const T& operator[](unsigned i) const noexcept { return items_[i]; }
};

template<>
class GameBuffer<char, 0> {
    std::unique_ptr<char[]> heap_;
    union {
        char local_[sizeof(char*)]{};
        unsigned capacity_;
    };
public:
    GameBuffer() = default;
    GameBuffer(const GameBuffer&) = delete;

    bool ensure(unsigned required) noexcept {
        const auto capacity = heap_ ? capacity_ : sizeof(local_);
        if (required <= capacity) return true;
        if (required > std::size_t(-1) / 2) return false;
        auto* next = new (std::nothrow) char[required];
        if (!next) return false;
        std::memcpy(next, data(), capacity);
        heap_.reset(next);
        capacity_ = required;
        return true;
    }
    char* data() noexcept { return heap_ ? heap_.get() : local_; }
    char& operator[](unsigned i) noexcept { return data()[i]; }
    const char& operator[](unsigned i) const noexcept { return heap_ ? heap_[i] : local_[i]; }
};
#endif

}
