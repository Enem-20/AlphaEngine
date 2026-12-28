#pragma once

#include "Pipeline.hpp"
#include "Presentation.hpp"
#include "../RenderTypes.hpp"
#include <functional>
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
    using Overlay = std::function_ref<void(VkCommandBuffer, VkExtent2D)>;
    struct Output {
        VkRenderPass pass;
        VkFormat format;
        VkFramebuffer framebuffer;
        VkExtent2D extent;
        bool present;
        bool depth{};
    };
    struct Final {
        Output target;
        Overlay overlay;
    };

    explicit Fullscreen(VkDevice device) : device_(device) {}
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
    VkDeviceSize targetBytes() const noexcept;
    PostProcess(const PostProcess&) = delete;
    PostProcess& operator=(const PostProcess&) = delete;

    Status init(VkFormat color, VkDescriptorSetLayout textures);
    VkImageView sceneView(std::size_t index) const noexcept;
    Status record(VkCommandBuffer, const Pipeline&, std::size_t index, const FrameStyle&, Fullscreen::Batch&,
                  const Fullscreen::Final&);

private:
    const VulkanDevice& gpu_;
    const Presentation& display_;
    Fullscreen programs_;
    VkFormat format_{};
    VkSampler sampler_{};
    VkDescriptorPool pool_{};
    VkDescriptorSetLayout layout_{};
    VkRenderPass intermediate_{};
    std::vector<Target> targets_;

    Status addImage(Target&, std::size_t index);
};

}
