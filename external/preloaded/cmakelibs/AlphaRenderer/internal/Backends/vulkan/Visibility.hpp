#pragma once

#include "../RenderTypes.hpp"
#include <vulkan/vulkan_core.h>
#include <memory>

namespace Alpha::Engine::Render {
class VulkanDevice;
class TextureBatch;

namespace vulkan {
class SpriteStream;

// Each in-flight frame owns its scratch and descriptors. Command recording
// workers only read the prepared plan. No GPU results cross back to the CPU.
class Visibility final {
    struct Resources;
    const VulkanDevice& gpu_;
    std::unique_ptr<Resources> resources_;

public:
    explicit Visibility(const VulkanDevice&);
    ~Visibility();
    Visibility(const Visibility&) = delete;
    Visibility& operator=(const Visibility&) = delete;
    Status prepare(const SpriteStream&, std::span<const Quad>, const TextureBatch&, VkExtent2D);
    void record(VkCommandBuffer) const;
    bool draw(VkCommandBuffer, std::uint32_t first) const;
    std::size_t size() const noexcept;
    VkDeviceSize bytes() const noexcept;
};
}
}
