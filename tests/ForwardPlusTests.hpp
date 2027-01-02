#pragma once
#include "Check.hpp"
#include "vulkan/ForwardPlus.hpp"
#include "vulkan/MappedBuffer.hpp"
#include "vulkan/Presentation.hpp"
#include <cstring>

inline void checkForwardPlus(const Alpha::Engine::Render::VulkanDevice& gpu) {
    using namespace Alpha::Engine::Render::vulkan;
    VkPhysicalDeviceProperties properties{};
    vkGetPhysicalDeviceProperties(gpu.physical, &properties);
    VkPhysicalDeviceMemoryProperties memory{};
    vkGetPhysicalDeviceMemoryProperties(gpu.physical, &memory);
    constexpr VkExtent2D view{37, 21};
    constexpr unsigned capacity = 70;
    constexpr LightTiles grid(view.width, view.height, capacity);
    static_assert(grid.columns == 3 && grid.rows == 2 && grid.blocks == 3 && grid.maskBytes() == 72);
    ForwardPlus pass(gpu.device);
    CHECK_ERROR(pass.init(properties.limits, {}, capacity));
    CHECK_ERROR(pass.init(properties.limits, view, UINT32_MAX));
    MUST(pass.init(properties.limits, view, capacity));

    std::array<ForwardPlus::Sphere, capacity> lights;
    lights.fill({0, 0, -50, .5f});
    for (unsigned i : {0u, 31u, 64u, 69u}) lights[i] = ForwardPlus::Sphere::directional();
    lights[1] = {-21, -5, 21, .1f};   // Centre of the first tile.
    lights[32] = {-5, 11, 21, .1f};   // Touches four tiles at pixel (16,16).
    lights[33] = {-42, -10, 42, .1f}; // Same ray as light 1 but outside the depth interval.
    lights[63] = {33, 17, 21, .1f};   // Last partial tile.
    lights[65] = {66, 34, 42, .1f};
    lights[66] = {0, 0, 0, 1};       // Crosses the camera plane.
    std::array<ForwardPlus::Depth, grid.count()> depths;
    depths.fill({20, 24});
    depths.back() = {30, 10};         // Missing depth must keep candidates.
    MappedBuffer input(gpu.device), ranges(gpu.device), output(gpu.device);
    MUST(input.reserve(memory, sizeof(lights), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT));
    MUST(ranges.reserve(memory, sizeof(depths), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT));
    MUST(output.reserve(memory, grid.maskBytes(), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT));
    std::memcpy(input.data(), lights.data(), sizeof(lights));
    std::memcpy(ranges.data(), depths.data(), sizeof(depths));

    VkDescriptorPool pool{};
    const VkDescriptorPoolSize resources{VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 6};
    const VkDescriptorPoolCreateInfo create{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO, nullptr, 0, 2, 1, &resources};
    CHECK(vkCreateDescriptorPool(gpu.device, &create, nullptr, &pool) == VK_SUCCESS);
    ForwardPlus::Bindings opaque, transparent;
    auto buffer = [](const MappedBuffer& b) { return ForwardPlus::Buffer{b.buffer(), b.capacity()}; };
    CHECK_ERROR(pass.bind(opaque, pool, buffer(input), buffer(input)));
    CHECK_ERROR(pass.bind(opaque, pool, buffer(input), {output.buffer(), 4}));
    MUST(pass.bind(opaque, pool, buffer(input), buffer(output), buffer(ranges)));
    MUST(pass.bind(transparent, pool, buffer(input), buffer(output)));

    VkCommandPool commands{};
    const VkCommandPoolCreateInfo commandPool{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO, nullptr, 0, gpu.family};
    CHECK(vkCreateCommandPool(gpu.device, &commandPool, nullptr, &commands) == VK_SUCCESS);
    VkCommandBuffer cmd{};
    const VkCommandBufferAllocateInfo alloc{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO, nullptr, commands,
                                           VK_COMMAND_BUFFER_LEVEL_PRIMARY, 1};
    CHECK(vkAllocateCommandBuffers(gpu.device, &alloc, &cmd) == VK_SUCCESS);
    auto verify = [&](const ForwardPlus::Bindings& bindings, unsigned count) {
        CHECK(vkResetCommandPool(gpu.device, commands, 0) == VK_SUCCESS);
        const VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
        CHECK(vkBeginCommandBuffer(cmd, &begin) == VK_SUCCESS);
        CHECK_ERROR(pass.record(cmd, bindings, capacity + 1, 1));
        CHECK_ERROR(pass.record(cmd, bindings, count, 0));
        MUST(pass.record(cmd, bindings, count, 1));
        const VkMemoryBarrier read{VK_STRUCTURE_TYPE_MEMORY_BARRIER, nullptr,
                                   VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_HOST_READ_BIT};
        vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_HOST_BIT, 0,
                             1, &read, 0, nullptr, 0, nullptr);
        CHECK(vkEndCommandBuffer(cmd) == VK_SUCCESS);
        const VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO, nullptr, 0, nullptr, nullptr, 1, &cmd};
        CHECK(vkQueueSubmit(gpu.queue, 1, &submit, {}) == VK_SUCCESS);
        CHECK(vkQueueWaitIdle(gpu.queue) == VK_SUCCESS);
        std::array<std::uint32_t, grid.count() * grid.blocks> result;
        std::memcpy(result.data(), output.data(), sizeof(result));
        for (unsigned tile = 0; tile < grid.count(); ++tile)
            for (unsigned i = 0; i < grid.blocks * 32; ++i) {
                const bool present = result[i / 32 * grid.count() + tile] & (1u << (i % 32));
                const bool clipped = bindings.depth && tile != grid.count() - 1;
                const bool expected = i < count && (i == 0 || i == 31 || i == 64 || i == 69 ||
                    (i == 1 && tile == 0) || (i == 32 && tile % 3 < 2) ||
                    (i == 33 && !clipped && tile == 0) || ((i == 63 || i == 65) && tile == 5) ||
                    (i == 66 && !clipped));
                CHECK(present == expected);
            }
    };
    verify(opaque, capacity);
    verify(transparent, capacity);
    verify(transparent, 65);
    verify(opaque, 0);
    vkDestroyCommandPool(gpu.device, commands, nullptr);
    vkDestroyDescriptorPool(gpu.device, pool, nullptr);
}
