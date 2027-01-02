#pragma once

#include "Attachment.hpp"
#include "PostProcess.hpp"
#include "SpriteStream.hpp"

namespace Alpha::Engine::Render::vulkan {

class WindowPass {
    struct Target {
        Attachment depth;
        VkFramebuffer framebuffer{};
    };
    const VulkanDevice& gpu_;
    VkExtent2D extent_;
    VkFormat color_, depth_;
    std::vector<Target> targets_;

public:
    Pipeline pipeline;

    WindowPass(const VulkanDevice& gpu, VkExtent2D extent, VkFormat color, VkFormat depth, std::size_t count)
        : gpu_(gpu), extent_(extent), color_(color), depth_(depth), targets_(count), pipeline(gpu.device, gpu.pipelineCache.get()) {}
    WindowPass(const WindowPass&) = delete;
    WindowPass& operator=(const WindowPass&) = delete;
    ~WindowPass() { clearTargets(); }

    VkDeviceSize targetBytes() const noexcept {
        VkDeviceSize bytes{};
        for (const auto& target : targets_) bytes += target.depth.bytes;
        return bytes;
    }

    // Release framebuffers before destroying the old swapchain's views. The
    // pipeline only depends on the attachment formats, not the window extent.
    void clearTargets() noexcept {
        for (auto& target : targets_) {
            vkDestroyFramebuffer(gpu_.device, target.framebuffer, nullptr);
            target.depth.destroy(gpu_.device);
        }
        targets_.clear();
    }

    bool rebind(VkExtent2D extent, VkFormat color, VkFormat depth, std::size_t count) {
        if (!targets_.empty() || color != color_ || depth != depth_) return false;
        extent_ = extent;
        targets_.resize(count);
        return true;
    }

    static bool needsDepth(std::span<const Quad> quads, std::span<const DrawRun> runs) {
        return std::ranges::any_of(runs, [&](const auto& run) {
            const auto& quad = quads[run.first];
            const auto& state = quad.state;
            return state.stencil != Compare::Off || state.depthWrite > 0 ||
                   (state.depth == Compare::Auto ? quad.world() : state.depth != Compare::Off);
        });
    }

    Status init(VkDescriptorSetLayout textures, bool offscreen = false) {
        return pipeline.init(color_, textures, depth_, VK_SAMPLE_COUNT_1_BIT, offscreen, false);
    }

    Result<Fullscreen::Output> output(std::size_t index, VkImageView color) {
        auto& target = targets_[index];
        const bool depth = depth_ != VK_FORMAT_UNDEFINED;
        if (!target.framebuffer) {
            if (depth) {
                auto status = target.depth.create(gpu_, extent_, depth_, VK_SAMPLE_COUNT_1_BIT,
                    VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT, VK_IMAGE_ASPECT_DEPTH_BIT);
                if (!status) {
                    target.depth.destroy(gpu_.device);
                    return std::unexpected(std::move(status).error());
                }
            }
            const VkImageView attachments[]{color, target.depth.view};
            const VkFramebufferCreateInfo info{VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO, nullptr, 0,
                pipeline.renderPass, depth ? 2u : 1u, attachments, extent_.width, extent_.height, 1};
            auto status = createHandle(target.framebuffer, "Create window framebuffer", vkCreateFramebuffer,
                                       gpu_.device, &info);
            if (!status) {
                target.depth.destroy(gpu_.device);
                return std::unexpected(std::move(status).error());
            }
        }
        return Fullscreen::Output{pipeline.renderPass, color_, target.framebuffer, extent_, true, depth};
    }
};

}
