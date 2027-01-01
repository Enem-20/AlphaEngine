#ifndef ALPHA_VULKAN_INDEXED_CAPACITY_HPP
#define ALPHA_VULKAN_INDEXED_CAPACITY_HPP

// Shared by the fixed-size sampler array in GLSL and its Vulkan descriptor set.
#define ALPHA_VULKAN_INDEXED_CAPACITY 1024
#ifdef __cplusplus
namespace Alpha::Engine::Render::vulkan {
inline constexpr unsigned indexedCapacity = ALPHA_VULKAN_INDEXED_CAPACITY;
}
#undef ALPHA_VULKAN_INDEXED_CAPACITY
#endif

#endif
