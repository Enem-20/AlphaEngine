#pragma once

#include "VulkanCheck.hpp"
#include <cstddef>

namespace Alpha::Engine::Render::vulkan {

class MappedBuffer {
    VkDevice device_;
    VkBuffer buffer_{};
    VkDeviceMemory allocation_{};
    std::byte* data_{};
    VkDeviceSize capacity_{};

    void release() {
        if (data_) vkUnmapMemory(device_, allocation_);
        vkDestroyBuffer(device_, buffer_, nullptr);
        vkFreeMemory(device_, allocation_, nullptr);
        buffer_ = {};
        allocation_ = {};
        data_ = nullptr;
        capacity_ = 0;
    }

public:
    explicit MappedBuffer(VkDevice device) : device_(device) {}
    MappedBuffer(const MappedBuffer&) = delete;
    MappedBuffer& operator=(const MappedBuffer&) = delete;
    ~MappedBuffer() { release(); }

    VkBuffer buffer() const { return buffer_; }
    std::byte* data() const { return data_; }
    VkDeviceSize capacity() const { return capacity_; }
    bool fits(VkDeviceSize bytes) const {
        return capacity_ >= bytes && (capacity_ <= 65536 || capacity_ / 2 <= bytes);
    }

    Status reserve(const VkPhysicalDeviceMemoryProperties& memory, VkDeviceSize bytes, VkBufferUsageFlags usage) {
        if (capacity_ >= bytes) return {};
        release();
        constexpr auto flags = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
        if (auto status = createBuffer(device_, memory, bytes, usage, flags, buffer_, allocation_); !status)
            return status;
        void* mapped{};
        if (auto status = check(vkMapMemory(device_, allocation_, 0, bytes, 0, &mapped), "Map Vulkan buffer"); !status)
            return status;
        data_ = static_cast<std::byte*>(mapped);
        capacity_ = bytes;
        return {};
    }
};

}
