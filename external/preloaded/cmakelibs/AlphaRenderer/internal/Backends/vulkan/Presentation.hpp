#pragma once
#include "PipelineCache.hpp"

#include <Alpha/Contracts/Graphics.hpp>
#include <Alpha/Contracts/Result.hpp>
#include <vulkan/vulkan_core.h>
#include <cstdint>
#include <memory>
#include <vector>

namespace Alpha::Engine::Render {

namespace vulkan { class EmbeddedFrame; }
struct FrameOutput;

class VulkanDevice final {
public:
    VulkanDevice() = default;
    ~VulkanDevice();
    VulkanDevice(const VulkanDevice&) = delete;
    VulkanDevice& operator=(const VulkanDevice&) = delete;
    Status init(VkInstance instance, VkSurfaceKHR surface, const GraphicsOptions& options);

    VkPhysicalDevice physical{};
    VkDevice device{};
    VkQueue queue{};
    VkQueue presentQueue{};
    std::uint32_t family{}, presentFamily{};
    std::uint32_t timestampBits{};
    bool compute{}, geometry{}, tessellation{}, wireframe{}, bindlessTextures{};
    GpuVisibility gpuVisibility{GpuVisibility::Off};
    bool multiDrawIndirect{}, textureBC{}, textureETC2{};
    vulkan::PipelineCache pipelineCache;
    std::uint32_t textureBudgetMiB{};
    PFN_vkGetPhysicalDeviceMemoryProperties2KHR memoryProperties{};
    PFN_vkWaitSemaphoresKHR waitSemaphores{};
    PFN_vkQueueSubmit2KHR submit2{};
};

class Presentation final {
public:
    Presentation(const VulkanDevice&, VkSurfaceKHR, const FrameOutput&);
    ~Presentation();
    Presentation(const Presentation&) = delete;
    Presentation& operator=(const Presentation&) = delete;
    Status checkSupport() const;
    Result<PresentMode> choosePresentMode(PresentMode requested) const;

    Result<bool> resize(VkExtent2D desired, PresentMode mode);

    VkExtent2D extent{};
    VkFormat format{};
    VkSwapchainKHR swapchain{};
    std::unique_ptr<vulkan::EmbeddedFrame> embedded;
    PresentMode activeMode = PresentMode::Fifo;
    bool canReadback{};
    std::vector<VkImage> images;
    std::vector<VkImageView> views;
    std::vector<VkSemaphore> finished;

private:
    const VulkanDevice& gpu_;
    VkSurfaceKHR surface_{};
    Result<bool> createSwapchain(VkExtent2D desired, PresentMode mode);
    void releaseSwapchain() noexcept;
};

}
