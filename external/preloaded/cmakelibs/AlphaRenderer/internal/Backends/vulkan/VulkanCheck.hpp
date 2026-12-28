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

inline Status allocateMemory(VkDevice device, const VkPhysicalDeviceMemoryProperties& memory,
                             const VkMemoryRequirements& requirements, VkMemoryPropertyFlags required,
                             VkDeviceMemory& result) {
    for (std::uint32_t i = 0; i < memory.memoryTypeCount; ++i) {
        if (!(requirements.memoryTypeBits & (1u << i))) continue;
        if ((memory.memoryTypes[i].propertyFlags & required) != required) continue;
        const VkMemoryAllocateInfo info{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, nullptr, requirements.size, i};
        return createHandle(result, "Allocate Vulkan memory", vkAllocateMemory, device, &info);
    }
    return fail("No compatible Vulkan memory type");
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
    if (auto result = allocateMemory(device, memory, requirements, flags, allocation); !result) return result;
    return check(vkBindBufferMemory(device, buffer, allocation, 0), "Bind GPU buffer");
}

}
