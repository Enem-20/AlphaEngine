#pragma once

#include "Presentation.hpp"
#include <Alpha/Contracts/GpuProfile.hpp>

namespace Alpha::Engine::Render::vulkan {

// Include the local heap once even if several memory types expose it (including UMA).
inline void readMemoryBudget(GpuMemory& result, const VulkanDevice& gpu,
                             const VkPhysicalDeviceMemoryProperties& fallback) noexcept {
    VkPhysicalDeviceMemoryBudgetPropertiesEXT budget{};
    budget.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MEMORY_BUDGET_PROPERTIES_EXT;
    VkPhysicalDeviceMemoryProperties2KHR properties{};
    properties.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MEMORY_PROPERTIES_2_KHR;
    properties.pNext = &budget;
    if (gpu.memoryProperties) gpu.memoryProperties(gpu.physical, &properties);
    const auto& memory = gpu.memoryProperties ? properties.memoryProperties : fallback;
    for (std::uint32_t i = 0; i < memory.memoryHeapCount; ++i) {
        if (!(memory.memoryHeaps[i].flags & VK_MEMORY_HEAP_DEVICE_LOCAL_BIT)) continue;
        result.capacity += memory.memoryHeaps[i].size;
        result.usage += budget.heapUsage[i];
        result.budget += budget.heapBudget[i];
    }
}

}
