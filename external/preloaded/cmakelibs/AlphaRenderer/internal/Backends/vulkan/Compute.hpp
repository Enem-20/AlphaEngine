#pragma once

#include "../Shader.hpp"
#include <vulkan/vulkan_core.h>

namespace Alpha::Engine::Render {

class ComputePass {
public:
    struct Target {
        VkImage image{};
        VkImageView view{};
        VkBuffer buffer{};
    };
    struct Bindings {
        VkDescriptorSet set{};
        std::vector<VkImageMemoryBarrier> before, after;
    };

    explicit ComputePass(VkDevice device) : device_(device) {}
    ~ComputePass();
    ComputePass(const ComputePass&) = delete;
    ComputePass& operator=(const ComputePass&) = delete;

    Status init(const ShaderProgram&, const VkPhysicalDeviceLimits&, VkExtent2D);
    Status bind(Bindings&, VkDescriptorPool, VkSampler, std::span<const Target> inputs,
                std::span<const Target> outputs) const;
    void record(VkCommandBuffer, const Bindings&, const std::array<float, 4>& params) const;

private:
    VkDevice device_{};
    VkDescriptorSetLayout descriptors_{};
    VkPipelineLayout layout_{};
    VkPipeline pipeline_{};
    std::uint32_t width_{}, height_{};
};

}
