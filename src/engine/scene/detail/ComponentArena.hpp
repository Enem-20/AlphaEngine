#pragma once

#include <cstdint>
#include <new>

namespace Alpha::Engine::detail {
class ComponentArena {
    struct Block {
        unsigned bytes;
        Block* next;
    };
    static constexpr unsigned mask = sizeof(Block) - 1;
    Block* free_{};

    static auto address(void* data) noexcept { return reinterpret_cast<std::uintptr_t>(data); }
    static unsigned span(unsigned bytes) noexcept { return (bytes + mask) & ~mask; }

    static void merge(Block* block) noexcept {
        auto* next = block->next;
        if (next && address(block) + block->bytes == address(next)) {
            block->bytes += next->bytes;
            block->next = next->next;
        }
    }

public:
    ComponentArena(void* data, unsigned bytes) noexcept {
        const unsigned pad = -address(data) & mask;
        if (data && bytes >= pad + sizeof(Block))
            free_ = ::new (static_cast<unsigned char*>(data) + pad) Block{(bytes - pad) & ~mask, nullptr};
    }
    ComponentArena(const ComponentArena&) = delete;
    ComponentArena& operator=(const ComponentArena&) = delete;

    [[nodiscard, gnu::noinline]] void* allocate(unsigned bytes, unsigned alignment) noexcept {
        if (!bytes || bytes > ~mask || !alignment || (alignment & (alignment - 1))) return nullptr;
        const unsigned size = span(bytes);
        for (auto** link = &free_; *link; link = &(*link)->next) {
            auto* block = *link;
            const unsigned pad = -address(block) & (alignment - 1);
            if (pad > block->bytes || size > block->bytes - pad) continue;
            auto* data = reinterpret_cast<unsigned char*>(block) + pad;
            const unsigned tail = block->bytes - pad - size;
            auto* next = block->next;
            if (tail) next = ::new (data + size) Block{tail, next};
            if (pad) *block = {pad, next};
            else *link = next;
            return data;
        }
        return nullptr;
    }

    void release(void* data, unsigned bytes) noexcept {
        Block* before{};
        auto** link = &free_;
        while (*link && address(*link) < address(data)) {
            before = *link;
            link = &before->next;
        }
        auto* block = ::new (data) Block{span(bytes), *link};
        *link = block;
        merge(block);
        if (before) merge(before);
    }
};
}
