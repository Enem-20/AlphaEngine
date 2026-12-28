#pragma once

#include "PostProcess.hpp"

namespace Alpha::Engine::Render {

class GraphTargets final {
    struct Image;
    struct Node;
public:
    struct View {
        VkExtent2D extent;
        VkFramebuffer framebuffer;
        VkDescriptorSet albedo;
        std::span<const VkDescriptorSet> textures{};
    };

    GraphTargets(const VulkanDevice&, const Presentation&, Pipeline&);
    ~GraphTargets();
    VkDeviceSize targetBytes() const noexcept;
    GraphTargets(const GraphTargets&) = delete;
    GraphTargets& operator=(const GraphTargets&) = delete;

    Status init(std::shared_ptr<const RenderGraph>, VkDescriptorSetLayout, VkFormat color, VkFormat depth,
                VkSampleCountFlagBits);
    bool adopt(const std::shared_ptr<const RenderGraph>&);
    Status begin(std::size_t image, const std::array<float, 4>& background);
    View scene(std::size_t node) const;
    Pipeline* depthPipeline() const { return depthPipeline_.get(); }
    void dispatch(VkCommandBuffer, std::size_t node) const;
    Status fullscreen(VkCommandBuffer, std::size_t node, Fullscreen::Batch&, const Fullscreen::Final&);
    void finish() { programs_.finish(); }

private:
    const VulkanDevice& gpu_;
    const Presentation& display_;
    Pipeline& pipeline_;
    Fullscreen programs_;
    std::shared_ptr<const RenderGraph> graph_;
    std::unique_ptr<Pipeline> depthPipeline_;
    VkFormat color_{}, depth_{}, encodedDepth_{};
    VkSampleCountFlagBits samples_{};
    VkDescriptorSetLayout layout_{};
    VkSampler sampler_{};
    VkDescriptorPool pool_{};
    VkRenderPass intermediate_{};
    std::vector<Node> nodes_;
    std::vector<Image> images_;
    std::size_t image_{};

    Status allocate(Image&, std::size_t node);
};

}
