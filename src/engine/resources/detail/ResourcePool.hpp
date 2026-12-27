#pragma once

#include <Alpha/Engine/GameLimits.hpp>
#include <Alpha/Engine/detail/GameArenas.hpp>
#include <cstring>
#include <type_traits>

namespace Alpha::Engine::packed {

template<class T, unsigned N>
class PoolStorage {
    static_assert(std::is_trivially_copyable_v<T>);
    static constexpr unsigned capacity = GameLimits::resources > N ? GameLimits::resources : N;
    struct Block {
        T items[capacity];
        unsigned char occupied[capacity]{};
        unsigned users{};
    };
    static_assert(alignof(Block) <= alignof(std::max_align_t));
    inline static Block* block_{};
    unsigned start_{}, count{}, reserved_{};

    static bool acquire() noexcept {
        if (!block_) {
            auto* data = detail::resourceArena().allocate(sizeof(Block));
            if (!data) return false;
            block_ = ::new (data) Block;
        }
        return true;
    }
    void release() noexcept {
        if (!reserved_) return;
        if (--block_->users) mark(false);
        else {
            detail::resourceArena().release(block_);
            block_ = nullptr;
        }
        start_ = count = reserved_ = 0;
    }
    void mark(bool used) noexcept {
        if (reserved_) std::memset(block_->occupied + start_, used, reserved_);
    }
public:
    constexpr PoolStorage() = default;
    constexpr ~PoolStorage() { if (reserved_) release(); }
    PoolStorage(PoolStorage&& other) noexcept : start_(other.start_), count(other.count), reserved_(other.reserved_) {
        other.start_ = other.count = other.reserved_ = 0;
    }
    PoolStorage& operator=(PoolStorage&& other) noexcept {
        if (this != &other) {
            release();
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
                release();
                start_ = capacity;
            } else if (count) std::memcpy(data(), other.data(), count * sizeof(T));
        }
        return *this;
    }
    bool valid() const noexcept { return start_ < capacity; }
    unsigned size() const noexcept { return count; }
    T* data() noexcept { return reserved_ ? block_->items + start_ : nullptr; }
    const T* data() const noexcept { return reserved_ ? block_->items + start_ : nullptr; }

    unsigned allocated() const noexcept { return reserved_; }
    bool reserve(unsigned n) {
        if (n > N || reserved_ > N || start_ > capacity - reserved_) return false;
        if (n <= reserved_) return true;
        if (!reserved_ && !acquire()) return false;
        if (reserved_ && start_ <= capacity - n) {
            unsigned end = reserved_;
            while (end < n && !block_->occupied[start_ + end]) ++end;
            if (end == n) {
                std::memset(block_->occupied + start_ + reserved_, 1, n - reserved_);
                reserved_ = n;
                return true;
            }
        }
        mark(false);
        unsigned run{};
        for (unsigned i = 0; i < capacity; ++i) {
            run = block_->occupied[i] ? 0 : run + 1;
            if (run < n) continue;
            const unsigned first = i + 1 - n;
            if (count && first != start_) std::memmove(block_->items + first, data(), count * sizeof(T));
            if (!reserved_) ++block_->users;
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
            release();
            start_ = 0;
            return true;
        }
        if (!reserve(n)) return false;
        if (n < count) {
            std::memset(block_->occupied + start_ + n, 0, reserved_ - n);
            reserved_ = count = n;
        }
        while (count < n) data()[count++] = {};
        return true;
    }
};

}
