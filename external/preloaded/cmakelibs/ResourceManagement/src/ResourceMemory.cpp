// SPDX-License-Identifier: MIT
#include "ResourceMemory.hpp"

#include <algorithm>
#include <bit>
#include <cstdlib>
#include <cstring>
#include <mutex>

namespace ResourceManagementDetail {

struct MemoryState {
    using Storage = ResourceBlock::Storage;
    std::mutex mutex;
    ResourceMemoryStats counters;
    std::byte* region{};
    std::byte* first{};
    bool owned{};

    explicit MemoryState(std::size_t capacity, std::byte* buffer = nullptr, bool own = false)
        : counters{capacity}, region(buffer), first(capacity ? buffer : nullptr), owned(own) {
        if (first) write(first, {capacity, nullptr});
    }
    ~MemoryState() { if (owned) std::free(region); }

    struct Range {
        std::size_t size;
        std::byte* next;
    };
    Range read(const std::byte* address) const noexcept {
        if (counters.capacity < sizeof(Range)) return {counters.capacity, nullptr};
        Range range;
        std::memcpy(&range, address, sizeof(range));
        return range;
    }
    void write(std::byte* address, Range range) const noexcept {
        if (counters.capacity >= sizeof(Range)) std::memcpy(address, &range, sizeof(range));
    }
    void link(std::byte* previous, std::byte* next) noexcept {
        if (previous) write(previous, {read(previous).size, next});
        else first = next;
    }

    bool take(Storage& out, std::size_t bytes, std::size_t alignment) noexcept {
        std::byte* previous = nullptr;
        auto* current = first;
        while (current) {
            const auto range = read(current);
            auto remaining = range.size;
            void* aligned = current;
            if (std::align(alignment, bytes, aligned, remaining)) {
                auto* data = static_cast<std::byte*>(aligned);
                const auto padding = range.size - remaining;
                const bool split = padding >= sizeof(Range) && remaining >= sizeof(Range);
                auto* base = split ? data : current;
                const auto available = split ? remaining : range.size;
                auto extent = std::max(std::min(counters.capacity, sizeof(Range)),
                                       bytes + (split ? 0 : padding));
                auto* next = range.next;
                if (available - extent >= sizeof(Range)) {
                    next = base + extent;
                    write(next, {available - extent, range.next});
                } else extent = available;
                if (split) write(current, {padding, next});
                else link(previous, next);
                out = {data, bytes, base, extent};
                return true;
            }
            previous = current;
            current = range.next;
        }
        return false;
    }

    void give(std::byte* base, std::size_t extent) noexcept {
        std::byte* previous = nullptr;
        auto* next = first;
        while (next && next < base) {
            previous = next;
            next = read(next).next;
        }
        if (base + extent == next) {
            const auto following = read(next);
            extent += following.size;
            next = following.next;
        }
        if (previous && previous + read(previous).size == base) {
            write(previous, {read(previous).size + extent, next});
        } else {
            write(base, {extent, next});
            link(previous, base);
        }
    }

    void shrink(Storage& block, std::size_t bytes) noexcept {
        const auto prefix = static_cast<std::size_t>(block.data - block.base);
        const auto extent = std::max(sizeof(Range), bytes + prefix);
        if (extent < block.extent && block.extent - extent >= sizeof(Range)) {
            give(block.base + extent, block.extent - extent);
            block.extent = extent;
        }
        block.size = bytes;
    }
};

}

using ResourceManagementDetail::MemoryState;

ResourceMemory ResourceMemory::dynamic(std::size_t limit) {
    ResourceMemory memory;
    memory.state_ = std::make_shared<MemoryState>(limit);
    return memory;
}

ResourceMemory ResourceMemory::fixed(std::span<std::byte> storage) {
    ResourceMemory memory;
    memory.state_ = std::make_shared<MemoryState>(storage.size(), storage.data());
    return memory;
}

ResourceResult<ResourceMemory> ResourceMemory::pool(std::size_t capacity) {
    if (capacity > PTRDIFF_MAX) return std::unexpected("Resource memory pool is too large");
    auto* region = static_cast<std::byte*>(capacity ? std::malloc(capacity) : nullptr);
    if (!region && capacity) return std::unexpected("Resource memory pool allocation failed");
    ResourceMemory memory;
    memory.state_ = std::make_shared<MemoryState>(capacity, region, true);
    return memory;
}

ResourceMemoryStats ResourceMemory::stats() const noexcept {
    if (!state_) return {};
    std::lock_guard lock(state_->mutex);
    return state_->counters;
}

ResourceResult<ResourceBlock> ResourceMemory::allocate(
    std::size_t bytes, std::size_t alignment) const noexcept {
    std::unique_lock<std::mutex> lock;
    if (state_) lock = std::unique_lock(state_->mutex);
    const auto failure = [&](const char* error) -> ResourceResult<ResourceBlock> {
        if (state_) ++state_->counters.failures;
        return std::unexpected(error);
    };
    if (!std::has_single_bit(alignment) || alignment > PTRDIFF_MAX)
        return failure("Resource memory alignment is invalid");
    if (!bytes) return ResourceBlock{};
    if (state_ && bytes > state_->counters.capacity - state_->counters.used)
        return failure("Resource memory budget exhausted");

    ResourceBlock result;
    if (state_ && state_->region) {
        if (!state_->take(result.storage_, bytes, alignment))
            return failure("Resource memory has no suitable free range");
    } else {
        const auto extra = alignment > alignof(std::max_align_t) ? alignment - 1 : 0;
        if (bytes > PTRDIFF_MAX - extra) return failure("Resource memory request is too large");
        auto extent = bytes + extra;
        auto* base = static_cast<std::byte*>(std::malloc(extent));
        if (!base) return failure("Resource memory allocation failed");
        void* data = base;
        if (extra) {
            auto space = extent;
            std::align(alignment, bytes, data, space);
        }
        result.storage_ = {static_cast<std::byte*>(data), bytes, base, extent};
    }
    if (state_) {
        result.state_ = state_;
        auto& stats = state_->counters;
        stats.used += bytes;
        stats.reserved += result.storage_.extent;
        ++stats.allocations;
        stats.peak = std::max(stats.peak, stats.used);
        stats.peakReserved = std::max(stats.peakReserved, stats.reserved);
    }
    return result;
}

ResourceBlock::ResourceBlock(ResourceBlock&& other) noexcept
    : storage_(std::exchange(other.storage_, {})), state_(std::move(other.state_)) {}

ResourceBlock& ResourceBlock::operator=(ResourceBlock&& other) noexcept {
    if (this != &other) {
        reset();
        storage_ = std::exchange(other.storage_, {});
        state_ = std::move(other.state_);
    }
    return *this;
}

ResourceBlock::~ResourceBlock() { reset(); }

void ResourceBlock::reset() noexcept {
    if (!storage_.base) return;
    if (state_) {
        std::lock_guard lock(state_->mutex);
        if (state_->region) state_->give(storage_.base, storage_.extent);
        else std::free(storage_.base);
        state_->counters.used -= storage_.size;
        state_->counters.reserved -= storage_.extent;
        --state_->counters.allocations;
    } else std::free(storage_.base);
    storage_ = {};
    state_.reset();
}

bool ResourceBlock::shrink(std::size_t bytes) noexcept {
    if (bytes > size()) return false;
    if (bytes == size()) return true;
    if (!bytes) {
        reset();
        return true;
    }
    const auto oldSize = size();
    const auto oldExtent = storage_.extent;
    std::unique_lock<std::mutex> lock;
    if (state_) lock = std::unique_lock(state_->mutex);
    if (state_ && state_->region) {
        state_->shrink(storage_, bytes);
    } else {
        if (storage_.extent != oldSize) return false;
        auto* data = static_cast<std::byte*>(std::realloc(storage_.base, bytes));
        if (!data) return false;
        storage_ = {data, bytes, data, bytes};
    }
    if (state_) {
        state_->counters.used -= oldSize - bytes;
        state_->counters.reserved -= oldExtent - storage_.extent;
    }
    return true;
}
