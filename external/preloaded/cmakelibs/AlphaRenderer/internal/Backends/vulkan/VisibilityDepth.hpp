#pragma once

#include "../VisibilityGrid.hpp"
#include "MappedBuffer.hpp"
#include "Presentation.hpp"
#include <cstring>

namespace Alpha::Engine::Render::vulkan {

// Owned by a frame slot. The fence has signalled before prepare() and the
// host-coherent writes are visible to compute at submission. No readback.
class VisibilityDepth {
    MappedBuffer buffer_;
    bool active_{};

public:
    explicit VisibilityDepth(VkDevice device) noexcept : buffer_(device) {}
    explicit operator bool() const noexcept { return active_; }
    VkDescriptorBufferInfo binding() const noexcept {
        return {buffer_.buffer(), 0, sizeof(DepthPyramid)};
    }

    Status prepare(const VulkanDevice& gpu, const VisibilityGrid* grid) {
        active_ = false;
        if (!grid) return {};
        if (!buffer_.data()) {
            VkPhysicalDeviceMemoryProperties memory{};
            vkGetPhysicalDeviceMemoryProperties(gpu.physical, &memory);
            if (auto status = buffer_.reserve(memory, sizeof(DepthPyramid), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT); !status)
                return status;
        }
        // Reduce in ordinary RAM. Reading mapped write-combined memory to
        // compute the next level would stall the CPU on discrete devices.
        const DepthPyramid pyramid(*grid);
        std::memcpy(buffer_.data(), pyramid.cells.data(), sizeof(pyramid));
        active_ = true;
        return {};
    }
};
}
