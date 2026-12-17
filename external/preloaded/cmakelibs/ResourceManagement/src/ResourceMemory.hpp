// SPDX-License-Identifier: MIT
#pragma once

#include "ResourceManagementEXPORT.hpp"
#include "ResourceResult.hpp"
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <type_traits>
#include <utility>

namespace ResourceManagementDetail {
struct MemoryState;
}

struct ResourceMemoryStats {
    std::size_t capacity{SIZE_MAX};
    std::size_t used{}, peak{}, allocations{}, failures{};
    std::size_t reserved{}, peakReserved{};
};

class RESOURCE_MANAGEMENT_EXPORT ResourceBlock {
public:
    ResourceBlock() noexcept = default;
    ResourceBlock(const ResourceBlock&) = delete;
    ResourceBlock& operator=(const ResourceBlock&) = delete;
    ResourceBlock(ResourceBlock&&) noexcept;
    ResourceBlock& operator=(ResourceBlock&&) noexcept;
    ~ResourceBlock();

    [[nodiscard]] std::byte* data() const noexcept { return storage_.data; }
    [[nodiscard]] std::size_t size() const noexcept { return storage_.size; }
    void reset() noexcept;

    [[nodiscard]] bool shrink(std::size_t bytes) noexcept;

private:
    friend class ResourceMemory;
    friend struct ResourceManagementDetail::MemoryState;
    struct Storage {
        std::byte* data{};
        std::size_t size{};
        std::byte* base{};
        std::size_t extent{};
    };
    Storage storage_;
    std::shared_ptr<ResourceManagementDetail::MemoryState> state_;
};

class RESOURCE_MANAGEMENT_EXPORT ResourceMemory {
public:
    ResourceMemory() noexcept = default;
    [[nodiscard]] bool isDefault() const noexcept { return !state_; }

    [[nodiscard]] static ResourceMemory dynamic(std::size_t limit = SIZE_MAX);
    [[nodiscard]] static ResourceMemory fixed(std::span<std::byte> storage);
    [[nodiscard]] static ResourceResult<ResourceMemory> pool(std::size_t capacity);

    [[nodiscard]] ResourceResult<ResourceBlock> allocate(
        std::size_t bytes, std::size_t alignment = alignof(std::max_align_t)) const noexcept;
    [[nodiscard]] ResourceMemoryStats stats() const noexcept;

    template<class T, class... Args> requires std::constructible_from<T, Args...> &&
        std::is_object_v<T> && (!std::is_array_v<T>)
    [[nodiscard]] ResourceResult<std::shared_ptr<T>> makeShared(Args&&... args) const {
        if (isDefault()) return std::make_shared<T>(std::forward<Args>(args)...);
        auto storage = allocate(sizeof(T), alignof(T));
        if (!storage) return std::unexpected(std::move(storage).error());
        auto* value = std::construct_at(reinterpret_cast<T*>(storage->data()), std::forward<Args>(args)...);
        return std::shared_ptr<T>(value, [block = std::move(*storage)](T* object) mutable noexcept {
            std::destroy_at(object);
            block.reset();
        });
    }

private:
    std::shared_ptr<ResourceManagementDetail::MemoryState> state_;
};
