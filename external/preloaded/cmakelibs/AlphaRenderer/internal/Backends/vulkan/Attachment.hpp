#pragma once

#include "Presentation.hpp"
#include "VulkanCheck.hpp"

namespace Alpha::Engine::Render {

inline constexpr VkFormat depthStencilFormats[]{
    VK_FORMAT_D24_UNORM_S8_UINT, VK_FORMAT_D32_SFLOAT_S8_UINT, VK_FORMAT_D16_UNORM_S8_UINT};

constexpr bool hasStencil(VkFormat format) noexcept {
    for (auto candidate : depthStencilFormats)
        if (candidate == format) return true;
    return false;
}

struct Attachment {
    VkImage image{};
    VkDeviceMemory memory{};
    VkImageView view{};
    VkDeviceSize bytes{};

    Status create(const VulkanDevice& gpu, VkExtent2D extent, VkFormat format, VkSampleCountFlagBits samples,
                  VkImageUsageFlags usage, VkImageAspectFlags aspect) {
        const auto device = gpu.device;
        const VkImageCreateInfo info{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO, nullptr, 0,
            VK_IMAGE_TYPE_2D, format, {extent.width, extent.height, 1},
            1, 1, samples, VK_IMAGE_TILING_OPTIMAL, usage,
            VK_SHARING_MODE_EXCLUSIVE, 0, nullptr, VK_IMAGE_LAYOUT_UNDEFINED};
        if (auto status = createHandle(image, "Create attachment image", vkCreateImage, device, &info); !status)
            return status;
        VkMemoryRequirements size{};
        vkGetImageMemoryRequirements(device, image, &size);
        VkPhysicalDeviceMemoryProperties properties{};
        vkGetPhysicalDeviceMemoryProperties(gpu.physical, &properties);
        std::uint32_t type = properties.memoryTypeCount;
        for (std::uint32_t i = 0; i < properties.memoryTypeCount; ++i) {
            if (!(size.memoryTypeBits & (1u << i))) continue;
            type = i;
            if (properties.memoryTypes[i].propertyFlags & VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT) break;
        }
        if (type == properties.memoryTypeCount) return fail("No Vulkan memory for framebuffer attachment");
        const VkMemoryAllocateInfo alloc{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, nullptr, size.size, type};
        if (auto status = createHandle(memory, "Allocate attachment image", vkAllocateMemory, device, &alloc); !status)
            return status;
        bytes = alloc.allocationSize;
        if (auto status = check(vkBindImageMemory(device, image, memory, 0), "Bind attachment image"); !status)
            return status;
        if ((aspect & VK_IMAGE_ASPECT_DEPTH_BIT) && hasStencil(format))
            aspect |= VK_IMAGE_ASPECT_STENCIL_BIT;
        const VkImageViewCreateInfo viewInfo{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO, nullptr, 0,
            image, VK_IMAGE_VIEW_TYPE_2D, format, {}, {aspect, 0, 1, 0, 1}};
        return createHandle(view, "Create attachment view", vkCreateImageView, device, &viewInfo);
    }

    void destroy(VkDevice device) noexcept {
        vkDestroyImageView(device, view, nullptr);
        vkDestroyImage(device, image, nullptr);
        vkFreeMemory(device, memory, nullptr);
        *this = {};
    }
};

}
