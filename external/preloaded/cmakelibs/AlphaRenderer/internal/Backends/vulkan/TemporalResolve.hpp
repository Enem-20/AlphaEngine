#pragma once

#include "Compute.hpp"

namespace Alpha::Engine::Render::vulkan {

// One view, one graphics queue. Each call to record() advances its history.
// Reset on cuts, discontinuities or discarded submissions. Recreate on resize.
class TemporalResolve {
    VkDevice device_{};
    ComputePass pass_;
    VkExtent2D size_{};
    VkBuffer histories_[2]{};
    VkDeviceMemory memory_[2]{};
    unsigned read_{};
    bool valid_{};

public:
    // Reprojection includes camera jitter. Depth is positive linear view Z.
    struct Motion {
        float previousMinusCurrentX{}, previousMinusCurrentY{};
        float depth{}, expectedPreviousDepth{};
    };
    static_assert(sizeof(Motion) == 16);
    struct Bindings {
        ComputePass::Bindings frames[2];
        const TemporalResolve* owner{};
    };

    explicit TemporalResolve(VkDevice device, VkPipelineCache cache = {}) : device_(device), pass_(device, cache) {}
    ~TemporalResolve() {
        for (unsigned i = 0; i < 2; ++i) {
            vkDestroyBuffer(device_, histories_[i], nullptr);
            vkFreeMemory(device_, memory_[i], nullptr);
        }
    }

    Status init(VkPhysicalDevice physical, VkExtent2D extent) {
        if (!physical || histories_[0] || !extent.width || !extent.height) return fail("Invalid temporal resolve view");
        VkPhysicalDeviceProperties properties{};
        vkGetPhysicalDeviceProperties(physical, &properties);
        if (extent.width > properties.limits.maxImageDimension2D || extent.height > properties.limits.maxImageDimension2D ||
            VkDeviceSize(extent.width) * extent.height > properties.limits.maxStorageBufferRange / sizeof(Motion))
            return fail("Temporal resolve exceeds device limits");
        VkPhysicalDeviceMemoryProperties types{};
        vkGetPhysicalDeviceMemoryProperties(physical, &types);
        constexpr auto flags = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT;
        for (unsigned i = 0; i < 2; ++i) {
            const auto bytes = VkDeviceSize(extent.width) * extent.height * 2 * sizeof(std::uint32_t);
            if (auto s = createBuffer(device_, types, bytes, flags, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT,
                                      histories_[i], memory_[i]); !s) return s;
        }
        static constexpr std::uint32_t code[] =
#include "temporal.comp.inc"
        ;
        static constexpr bool inputs[]{false, true, true}, outputs[]{true, false};
        constexpr ComputePass::Kernel shader{code, {8, 8, 1}, inputs, outputs};
        if (auto s = pass_.init(shader, properties.limits, extent); !s) return s;
        size_ = extent;
        return {};
    }

    Status bind(Bindings& slot, VkDescriptorPool pool, VkSampler sampler, VkImageView current,
                VkBuffer motion, VkDeviceSize motionBytes, VkImage output, VkImageView outputView) const {
        if (!size_.width || !pool || !sampler || !current || !motion || !output || !outputView ||
            current == outputView || motionBytes != VkDeviceSize(size_.width) * size_.height * sizeof(Motion))
            return fail("Invalid temporal resolve inputs");
        slot.owner = nullptr;
        for (unsigned i = 0; i < 2; ++i) {
            const ComputePass::Target src[]{{.view=current}, {.buffer=motion}, {.buffer=histories_[i]}};
            const ComputePass::Target dst[]{{.buffer=histories_[1 - i]}, {output, outputView}};
            if (auto s = pass_.bind(slot.frames[i], pool, sampler, src, dst); !s) return s;
        }
        slot.owner = this;
        return {};
    }

    void reset() noexcept { valid_ = false; }
    Status record(VkCommandBuffer command, const Bindings& slot, float weight = .9f, float depthError = .01f) {
        if (!command || slot.owner != this || !(weight >= 0 && weight <= 1 && depthError >= 0 && depthError <= 1))
            return fail("Invalid temporal resolve dispatch");
        pass_.record(command, slot.frames[read_],
                     {float(size_.width), float(size_.height), valid_ ? weight : 0.f, depthError});
        valid_ = true;
        read_ ^= 1;
        return {};
    }
};
}
