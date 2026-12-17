#pragma once

#include <Alpha/Contracts/Result.hpp>
#include <cstddef>
#include <new>
#include <type_traits>

namespace Alpha::Engine {

class GameArena {
    unsigned char* buffer_;
    unsigned capacity_, used_{}, peak_{};
public:
    GameArena(void* buffer, unsigned bytes) noexcept
        : buffer_(static_cast<unsigned char*>(buffer)), capacity_(buffer ? bytes : 0) {}
    GameArena(const GameArena&) = delete;
    GameArena& operator=(const GameArena&) = delete;
    unsigned used() const noexcept { return used_; }
    unsigned available() const noexcept { return capacity_ - used_; }
    unsigned peak() const noexcept { return peak_; }
    void reset() noexcept { used_ = 0; }
    [[nodiscard]] Status rewind(unsigned offset) {
        if (offset > used_) return fail("Invalid arena offset");
        used_ = offset;
        return {};
    }

    [[nodiscard]] Result<void*> allocate(unsigned bytes, unsigned alignment = alignof(void*)) {
        if (!bytes || !alignment || (alignment & (alignment - 1))) return fail("Invalid allocation");
        if (bytes > available()) return fail("Arena full");
        const unsigned pad = -reinterpret_cast<std::size_t>(buffer_ + used_) & (alignment - 1);
        if (pad > available() - bytes) return fail("Arena full");
        auto* result = buffer_ + used_ + pad;
        used_ += pad + bytes;
        if (used_ > peak_) peak_ = used_;
        return result;
    }

    template<class T, class... Args>
    [[nodiscard]] Result<T*> emplace(Args&&... args) {
        static_assert(std::is_trivially_destructible_v<T> && std::is_nothrow_constructible_v<T, Args...>);
        static_assert(sizeof(T) <= ~0u);
        auto data = allocate(sizeof(T), alignof(T));
        if (!data) return fail(data.error());
        return ::new (*data) T(static_cast<Args&&>(args)...);
    }
};

}
