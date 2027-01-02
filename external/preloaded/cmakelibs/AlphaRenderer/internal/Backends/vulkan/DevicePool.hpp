#pragma once

#include "VulkanCheck.hpp"
#include <algorithm>
#include <bit>
#include <memory>
#include <mutex>
#include <vector>

namespace Alpha::Engine::Render::vulkan {

// Ranges are kept sorted, disjoint and coalesced. A block is shared only by
// one kind of resource, so bufferImageGranularity never crosses a boundary.
class DeviceRanges {
    struct Range { VkDeviceSize begin, end; };
    std::vector<Range> free_;

public:
    explicit DeviceRanges(VkDeviceSize size) : free_{{0, size}} {}
    VkDeviceSize acquire(VkDeviceSize size, VkDeviceSize alignment) {
        if (!size || !std::has_single_bit(alignment)) return VK_WHOLE_SIZE;
        for (auto it = free_.begin(); it != free_.end(); ++it) {
            const auto [begin, end] = *it;
            const auto pad = (-begin) & (alignment - 1);
            if (pad > end - begin || size > end - begin - pad) continue;
            const auto offset = begin + pad;
            if (pad) {
                it->end = offset;
                if (offset + size != end) free_.insert(it + 1, {offset + size, end});
            } else if (offset + size == end) free_.erase(it);
            else it->begin += size;
            return offset;
        }
        return VK_WHOLE_SIZE;
    }

    void release(VkDeviceSize offset, VkDeviceSize size) {
        auto it = std::ranges::lower_bound(free_, offset, {}, &Range::begin);
        const auto end = offset + size;
        if (it != free_.begin() && (it - 1)->end == offset) {
            if (it != free_.end() && it->begin == end) {
                (it - 1)->end = it->end;
                free_.erase(it);
            } else (it - 1)->end = end;
        } else if (it != free_.end() && it->begin == end) it->begin = offset;
        else free_.insert(it, {offset, end});
    }

    struct Space { VkDeviceSize available{}, largest{}; };
    Space space() const {
        Space result;
        for (auto [begin, end] : free_) {
            result.available += end - begin;
            result.largest = std::max(result.largest, end - begin);
        }
        return result;
    }
};

struct DevicePage {
    VkDevice device;
    VkDeviceMemory memory;
    std::uint32_t type;
    VkDeviceSize size;
    DeviceRanges ranges;
    std::mutex mutex;

    DevicePage(VkDevice d, VkDeviceMemory m, std::uint32_t t, VkDeviceSize bytes)
        : device(d), memory(m), type(t), size(bytes), ranges(bytes) {}
    ~DevicePage() { vkFreeMemory(device, memory, nullptr); }
};

// The allocation is a member of the resource retained by in-flight frames.
// The pool has only weak references, so the last allocation frees its page.
class DeviceAllocation {
    friend class DevicePool;
    std::shared_ptr<DevicePage> page_;
    VkDeviceSize offset_{}, size_{};
public:
    DeviceAllocation() = default;
    DeviceAllocation(const DeviceAllocation&) = delete;
    DeviceAllocation& operator=(const DeviceAllocation&) = delete;
    ~DeviceAllocation() {
        if (page_) {
            std::lock_guard lock(page_->mutex);
            page_->ranges.release(offset_, size_);
        }
    }
    VkDeviceMemory memory() const { return page_->memory; }
    VkDeviceSize offset() const { return offset_; }
};

class DevicePool {
    std::vector<std::weak_ptr<DevicePage>> pages_;
    static constexpr VkDeviceSize initial = 256u << 10, maximum = 4u << 20;
public:
    struct Stats {
        VkDeviceSize reserved{}, free{}, fragmented{};
        std::uint32_t blocks{};
    };
    Stats stats() const {
        Stats result;
        for (const auto& ref : pages_) if (auto page = ref.lock()) {
            std::lock_guard lock(page->mutex);
            const auto [available, largest] = page->ranges.space();
            result.reserved += page->size;
            result.free += available;
            result.fragmented += available - largest;
            ++result.blocks;
        }
        return result;
    }

    // Single producer (texture preparation), releases can be on other threads.
    Status allocate(VkDevice device, const VkPhysicalDeviceMemoryProperties& memory,
                    const VkMemoryRequirements& req, DeviceAllocation& out) {
        if (out.page_ || !req.size || !std::has_single_bit(req.alignment))
            return fail("Invalid Vulkan suballocation");
        auto take = [&](const std::shared_ptr<DevicePage>& page) {
            std::lock_guard lock(page->mutex);
            const auto offset = page->ranges.acquire(req.size, req.alignment);
            if (offset == VK_WHOLE_SIZE) return false;
            out.page_ = page;
            out.offset_ = offset;
            out.size_ = req.size;
            return true;
        };
        std::erase_if(pages_, [](const auto& ref) { return ref.expired(); });
        for (auto it = pages_.rbegin(); it != pages_.rend(); ++it)
            if (auto page = it->lock(); page && (req.memoryTypeBits & (1u << page->type)) && take(page))
                return {};
        const auto type = memoryType(memory, req.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
        if (type == memory.memoryTypeCount) return fail("No device-local Vulkan memory type");
        const auto target = initial << std::min<std::size_t>(pages_.size(), 4);
        auto bytes = req.size > maximum / 2 ? req.size : std::max(target, std::bit_ceil(req.size));
        VkDeviceMemory handle{};
        auto reserve = [&] {
            const VkMemoryAllocateInfo info{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, nullptr, bytes, type};
            return createHandle(handle, "Allocate Vulkan page", vkAllocateMemory, device, &info);
        };
        if (auto status = reserve(); !status) {
            // A small resource may still fit a tight heap.
            if (bytes == req.size) return status;
            bytes = req.size;
            if (auto exact = reserve(); !exact) return exact;
        }
        auto page = std::make_shared<DevicePage>(device, handle, type, bytes);
        if (!take(page)) return fail("Cannot align resource in new Vulkan page");
        pages_.push_back(page);
        return {};
    }
};

}
