#pragma once

#include "Pipeline.hpp"
#include "Presentation.hpp"
#include "../RenderTypes.hpp"
#include <unordered_map>

namespace Alpha::Engine::Render {

VkClearValue clearColor(VkFormat, const std::array<float, 4>& background);

class Fullscreen final {
    struct Effect;
    std::unordered_map<std::uint64_t, std::shared_ptr<Effect>> programs_;
    std::uint64_t generation_{};
    VkDevice device_;
    std::array<float, 4> background_{};
public:
    using Batch = std::vector<std::shared_ptr<Effect>>;
    struct Overlay {
        std::span<const Quad> quads;
        std::span<const VkDescriptorSet> images;
    };
    struct Output {
        VkRenderPass pass;
        VkFormat format;
        VkFramebuffer framebuffer;
        VkExtent2D extent;
        bool present;
    };

    explicit Fullscreen(VkDevice device) : device_(device) {}
    static Status colorPass(VkDevice, VkFormat, bool present, VkRenderPass&);
    static Status framebuffer(VkDevice, VkRenderPass, VkExtent2D, VkImageView, VkFramebuffer&);
    static Status sampler(VkDevice, VkSampler&);
    static Status bind(VkDevice, VkDescriptorPool, VkDescriptorSetLayout, VkSampler,
                       std::span<const VkImageView>, std::uint32_t first, VkDescriptorSet&);
    void begin(const std::array<float, 4>& background) {
        ++generation_;
        background_ = background;
    }
    Status draw(VkCommandBuffer, const Pipeline&, const ProgramPtr&, const std::array<float, 4>& params,
                const Output&, VkPipelineLayout, std::span<const VkDescriptorSet>, Batch&, Overlay);
    void finish();
};

class PostProcess final {
    struct Target;
public:
    PostProcess(const VulkanDevice&, const Presentation&);
    ~PostProcess();
    PostProcess(const PostProcess&) = delete;
    PostProcess& operator=(const PostProcess&) = delete;

    Status init(VkFormat color, VkDescriptorSetLayout textures);
    VkImageView sceneView(std::size_t index) const noexcept;
    Status record(VkCommandBuffer, const Pipeline&, std::size_t index, const FrameStyle&, Fullscreen::Batch&,
                  Fullscreen::Overlay);

private:
    const VulkanDevice& gpu_;
    const Presentation& display_;
    Fullscreen programs_;
    VkFormat format_{};
    VkSampler sampler_{};
    VkDescriptorPool pool_{};
    VkDescriptorSetLayout layout_{};
    VkRenderPass intermediate_{};
    VkRenderPass final_{};
    std::vector<Target> targets_;

    Status addImage(Target&, std::size_t index);
};

}
