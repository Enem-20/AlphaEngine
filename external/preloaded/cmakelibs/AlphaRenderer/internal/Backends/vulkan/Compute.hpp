#pragma once

#include "VulkanCheck.hpp"
#include <algorithm>
#include <array>
#include <span>
#include <vector>

namespace Alpha::Engine::Render {

struct ShaderProgram;

class ComputePass {
public:
    struct Kernel {
        std::span<const std::uint32_t> spirv;
        std::array<std::uint32_t, 3> localSize;
        std::span<const bool> inputBuffers, outputBuffers;
    };
    struct Target {
        VkImage image{};
        VkImageView view{};
        VkBuffer buffer{};
    };
    struct Bindings {
        VkDescriptorSet set{};
        std::vector<VkImageMemoryBarrier> before, after;
    };

    explicit ComputePass(VkDevice device, VkPipelineCache cache = {}) : device_(device), cache_(cache) {}
    ~ComputePass();
    ComputePass(const ComputePass&) = delete;
    ComputePass& operator=(const ComputePass&) = delete;

    Status init(const ShaderProgram&, const VkPhysicalDeviceLimits&, VkExtent2D);
    Status init(const Kernel& shader, const VkPhysicalDeviceLimits& limits, VkExtent2D size) {
        return initialize(shader, limits, size);
    }
    Status bind(Bindings&, VkDescriptorPool, VkSampler, std::span<const Target> inputs,
                std::span<const Target> outputs) const;
    void record(VkCommandBuffer, const Bindings&, const std::array<float, 4>& params) const;

private:
    Status initialize(const auto&, const VkPhysicalDeviceLimits&, VkExtent2D);
    VkDevice device_{};
    VkPipelineCache cache_{};
    VkDescriptorSetLayout descriptors_{};
    VkPipelineLayout layout_{};
    VkPipeline pipeline_{};
    std::uint32_t width_{}, height_{};
};

}

#include "Compute.inl"
