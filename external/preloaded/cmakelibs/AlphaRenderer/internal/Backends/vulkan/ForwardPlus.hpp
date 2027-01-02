#pragma once

#include "Compute.hpp"
#include "ForwardPlusTiles.hpp"
#include <cmath>

namespace Alpha::Engine::Render::vulkan {

// Explicit per-view compute pass for native Vulkan render paths. The caller
// owns the storage buffers and allocates one set of bindings per frame slot.
class ForwardPlus {
public:
    // Camera space: x right, y down, z forward. Enclose spot cones in a
    // sphere too. Negative radius denotes an unbounded (directional) light.
    struct Sphere {
        float x{}, y{}, z{}, radius{};
        static constexpr Sphere directional() noexcept { return {0, 0, 0, -1}; }
    };
    struct Depth { float nearest{}, farthest{}; };
    static_assert(sizeof(Sphere) == 16 && sizeof(Depth) == 8);
    struct Buffer { VkBuffer handle{}; VkDeviceSize bytes{}; };
    struct Bindings {
        ComputePass::Bindings descriptors;
        const ForwardPlus* owner{};
        bool depth{};
    };

    explicit ForwardPlus(VkDevice device, VkPipelineCache cache = {}) : pass_(device, cache) {}

    Status init(const VkPhysicalDeviceLimits& limits, VkExtent2D view, unsigned capacity) {
        // The four push constants must represent each integer exactly.
        if (capacity_ || !view.width || !view.height || !capacity || capacity > (1u << 24) ||
            view.width > limits.maxFramebufferWidth || view.height > limits.maxFramebufferHeight ||
            view.width > (1u << 24) || view.height > (1u << 24))
            return fail("Invalid Forward+ view or capacity");
        const LightTiles grid(view.width, view.height, capacity);
        if (grid.count() > limits.maxStorageBufferRange / sizeof(std::uint32_t) / grid.blocks ||
            capacity > limits.maxStorageBufferRange / sizeof(Sphere))
            return fail("Forward+ storage exceeds device limits");
        static constexpr std::uint32_t code[] =
#include "forward_plus.comp.inc"
        ;
        static constexpr bool inputs[]{true, true}, outputs[]{true};
        constexpr ComputePass::Kernel shader{code, {grid.groupSize, grid.groupSize, 1}, inputs, outputs};
        capacity_ = capacity;
        if (auto result = pass_.init(shader, limits, {grid.columns, grid.rows * grid.blocks}); !result)
            return result;
        maxRange_ = limits.maxStorageBufferRange;
        view_ = view;
        return {};
    }

    Status bind(Bindings& slot, VkDescriptorPool pool, Buffer spheres, Buffer masks,
                Buffer depths = {VK_NULL_HANDLE, 0}) const {
        const LightTiles grid(view_.width, view_.height, capacity_);
        if (!maxRange_ || !pool || !spheres.handle || !masks.handle || spheres.handle == masks.handle ||
            spheres.bytes < capacity_ * sizeof(Sphere) || spheres.bytes > maxRange_ ||
            masks.bytes != grid.maskBytes() || masks.handle == depths.handle ||
            (depths.handle && (depths.bytes < grid.count() * sizeof(Depth) || depths.bytes > maxRange_)))
            return fail("Invalid Forward+ storage buffers");
        // Vulkan 1.0 requires all descriptors to be valid, including the
        // unused input when computing lists for transparent geometry.
        const ComputePass::Target input[]{{.buffer=spheres.handle}, {.buffer=depths.handle ? depths.handle : spheres.handle}};
        const ComputePass::Target output[]{{.buffer=masks.handle}};
        slot.owner = nullptr;
        if (auto result = pass_.bind(slot.descriptors, pool, {}, input, output); !result) return result;
        slot.depth = bool(depths.handle);
        slot.owner = this;
        return {};
    }

    Status record(VkCommandBuffer command, const Bindings& slot, unsigned count, float verticalFocal) const {
        if (!command || slot.owner != this || count > capacity_ || !std::isfinite(verticalFocal) || verticalFocal <= 0)
            return fail("Invalid Forward+ dispatch");
        pass_.record(command, slot.descriptors, {float(view_.width), float(view_.height), float(count),
                                                slot.depth ? verticalFocal : -verticalFocal});
        const VkMemoryBarrier ready{VK_STRUCTURE_TYPE_MEMORY_BARRIER, nullptr,
                                    VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT};
        vkCmdPipelineBarrier(command, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                             VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                             0, 1, &ready, 0, nullptr, 0, nullptr);
        return {};
    }

private:
    ComputePass pass_;
    VkExtent2D view_{};
    unsigned capacity_{}, maxRange_{};
};
}
