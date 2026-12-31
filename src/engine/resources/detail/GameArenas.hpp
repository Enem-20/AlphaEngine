#pragma once

#include <cstddef>
#include <cstdint>
#include <new>
#if !ALPHA_PS1 && !ALPHA_MEGADRIVE
#include <cstdlib>
#endif

namespace Alpha::Engine::detail {
#if ALPHA_PS1 || ALPHA_MEGADRIVE
class LifetimeArena;

class ArenaPool {
    struct alignas(std::max_align_t) Block {
        unsigned bytes;
        Block* next;
        Block* previous;
        LifetimeArena* owner{};
    };
    Block* free_{};
    unsigned capacity_{}, used_{}, peak_{};

    static auto address(const Block* block) noexcept { return reinterpret_cast<std::uintptr_t>(block); }

    static void merge(Block* block) noexcept {
        auto* next = block->next;
        if (next && address(block) + block->bytes == address(next)) {
            block->bytes += next->bytes;
            block->next = next->next;
        }
    }

    Block* acquire(unsigned bytes) noexcept {
        constexpr unsigned mask = alignof(Block) - 1;
        if (!bytes || bytes > available() || available() - bytes < sizeof(Block)) return nullptr;
        const unsigned size = (bytes + unsigned(sizeof(Block)) + mask) & ~mask;
        auto** link = &free_;
        while (*link && (*link)->bytes < size) link = &(*link)->next;
        if (!*link) return nullptr;
        auto* block = *link;
        const auto remaining = block->bytes - size;
        if (remaining >= sizeof(Block) + alignof(Block)) {
            auto* tail = reinterpret_cast<unsigned char*>(block) + size;
            *link = ::new (tail) Block{remaining, block->next, nullptr};
            block->bytes = size;
        } else *link = block->next;
        used_ += block->bytes;
        if (used_ > peak_) peak_ = used_;
        return block;
    }

    void recycle(Block* block) noexcept {
        block->owner = nullptr;
        used_ -= block->bytes;
        Block* before{};
        auto** link = &free_;
        while (*link && address(*link) < address(block)) {
            before = *link;
            link = &before->next;
        }
        block->next = *link;
        *link = block;
        merge(block);
        if (before) merge(before);
    }
    friend class LifetimeArena;

public:
    ArenaPool(void* data, unsigned bytes) noexcept {
        if (!data) return;
        constexpr unsigned mask = alignof(Block) - 1;
        const unsigned pad = -reinterpret_cast<std::uintptr_t>(data) & mask;
        if (bytes < pad + sizeof(Block)) return;
        capacity_ = (bytes - pad) & ~mask;
        free_ = ::new (static_cast<unsigned char*>(data) + pad) Block{capacity_, nullptr, nullptr};
    }
    ArenaPool(const ArenaPool&) = delete;
    ArenaPool& operator=(const ArenaPool&) = delete;
    unsigned capacity() const noexcept { return capacity_; }
    unsigned available() const noexcept { return capacity_ - used_; }
    unsigned used() const noexcept { return used_; }
    unsigned peak() const noexcept { return peak_; }
};

class LifetimeArena {
    using Block = ArenaPool::Block;
    ArenaPool& pool_;
    Block* head_{};
    unsigned used_{}, peak_{};

public:
    explicit LifetimeArena(ArenaPool& pool) noexcept : pool_(pool) {}
    LifetimeArena(const LifetimeArena&) = delete;
    LifetimeArena& operator=(const LifetimeArena&) = delete;
    unsigned used() const noexcept { return used_; }
    unsigned peak() const noexcept { return peak_; }

    [[nodiscard]] void* allocate(unsigned bytes) noexcept {
        auto* block = pool_.acquire(bytes);
        if (!block) return nullptr;
        block->owner = this;
        block->previous = nullptr;
        block->next = head_;
        if (head_) head_->previous = block;
        head_ = block;
        used_ += block->bytes;
        if (used_ > peak_) peak_ = used_;
        return block + 1;
    }

    void release(void* data) noexcept {
        if (!data) return;
        auto* block = static_cast<Block*>(data) - 1;
        if (block->owner != this) return;
        if (block->previous) block->previous->next = block->next;
        else head_ = block->next;
        if (block->next) block->next->previous = block->previous;
        used_ -= block->bytes;
        pool_.recycle(block);
    }

    void reset() noexcept {
        while (head_) release(head_ + 1);
    }
};

struct GameArenas {
    ArenaPool pool;
    LifetimeArena resources{pool}, scene{pool}, frame{pool};
    unsigned reserved;
    GameArenas(void* data, unsigned bytes) noexcept : pool(data, bytes), reserved(data ? bytes : 0) {}
};

#if defined(__mips__)
GameArenas& gameArenas() noexcept;
#else
inline GameArenas& gameArenas() noexcept {
#if ALPHA_MEGADRIVE
    alignas(std::max_align_t) static unsigned char storage[4096];
#else
    alignas(std::max_align_t) static unsigned char storage[2 * 1024 * 1024];
#endif
    static GameArenas arenas(storage, sizeof(storage));
    return arenas;
}
#endif
inline auto& resourceArena() noexcept { return gameArenas().resources; }
inline auto& sceneArena() noexcept { return gameArenas().scene; }
inline auto& frameArena() noexcept { return gameArenas().frame; }
#else
struct NativeStorage {
    static void* allocate(std::size_t bytes) noexcept { return std::malloc(bytes); }
    static void release(void* data) noexcept { std::free(data); }
};
inline NativeStorage resourceArena() noexcept { return {}; }
inline NativeStorage sceneArena() noexcept { return {}; }
inline NativeStorage frameArena() noexcept { return {}; }
#endif
}
