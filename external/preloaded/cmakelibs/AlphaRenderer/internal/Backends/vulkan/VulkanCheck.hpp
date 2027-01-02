#pragma once

#include <Alpha/Contracts/Result.hpp>
#include <cstdint>
#include <vulkan/vulkan_core.h>

namespace Alpha::Engine::Render {

inline Status check(VkResult result, const char* operation) {
    if (result != VK_SUCCESS)
        return fail(std::string(operation) + " failed (VkResult " + std::to_string(result) + ")");
    return {};
}

template<class T, class Function, class... Args>
Status createHandle(T& handle, const char* operation, Function create, Args... args) {
    T value{};
    if (auto status = check(create(args..., nullptr, &value), operation); !status) return status;
    handle = value;
    return {};
}

inline std::uint32_t memoryType(const VkPhysicalDeviceMemoryProperties& memory, std::uint32_t bits,
                                VkMemoryPropertyFlags required, VkMemoryPropertyFlags preferred = 0) {
    auto selected = memory.memoryTypeCount;
    for (std::uint32_t i = 0; i < memory.memoryTypeCount; ++i) {
        if (!(bits & (1u << i))) continue;
        if ((memory.memoryTypes[i].propertyFlags & required) != required) continue;
        if (selected == memory.memoryTypeCount) selected = i;
        if ((memory.memoryTypes[i].propertyFlags & preferred) == preferred) {
            selected = i;
            break;
        }
    }
    return selected;
}

inline Status allocateMemory(VkDevice device, const VkPhysicalDeviceMemoryProperties& memory,
                             const VkMemoryRequirements& requirements, VkMemoryPropertyFlags required,
                             VkDeviceMemory& result, VkMemoryPropertyFlags preferred = 0) {
    const auto selected = memoryType(memory, requirements.memoryTypeBits, required, preferred);
    if (selected == memory.memoryTypeCount) return fail("No compatible Vulkan memory type");
    const VkMemoryAllocateInfo info{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, nullptr, requirements.size, selected};
    return createHandle(result, "Allocate Vulkan memory", vkAllocateMemory, device, &info);
}

inline Status createBuffer(VkDevice device, const VkPhysicalDeviceMemoryProperties& memory, VkDeviceSize size,
                           VkBufferUsageFlags usage, VkMemoryPropertyFlags flags, VkBuffer& buffer,
                           VkDeviceMemory& allocation) {
    const VkBufferCreateInfo info{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, nullptr, 0, size,
                                  usage, VK_SHARING_MODE_EXCLUSIVE, 0, nullptr};
    auto status = createHandle(buffer, "Create GPU buffer", vkCreateBuffer, device, &info);
    if (!status) return status;
    VkMemoryRequirements requirements{};
    vkGetBufferMemoryRequirements(device, buffer, &requirements);
    const auto preferred = usage == VK_BUFFER_USAGE_TRANSFER_DST_BIT ? VK_MEMORY_PROPERTY_HOST_CACHED_BIT : 0u;
    if (auto result = allocateMemory(device, memory, requirements, flags, allocation, preferred); !result) return result;
    return check(vkBindBufferMemory(device, buffer, allocation, 0), "Bind GPU buffer");
}

}
