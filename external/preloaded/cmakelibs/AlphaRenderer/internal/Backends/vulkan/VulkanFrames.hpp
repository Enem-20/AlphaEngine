#pragma once

#include "Pipeline.hpp"
#include "Textures.hpp"
#include "Attachment.hpp"
#include "PostProcess.hpp"
#include "GraphTargets.hpp"
#include "../RenderTypes.hpp"
#include "../SpritePacking.hpp"

#include <Alpha/Contracts/DispatchPolicy.hpp>
#include <Alpha/Contracts/GpuProfile.hpp>
#include <memory>
#include <optional>
#include <span>

namespace Alpha::Engine::Render {

namespace vulkan { class WindowPass; }

class VulkanFrames final {
public:
    VulkanFrames(const JobService&, const std::uint32_t&, const VulkanDevice&, VkSurfaceKHR, VkDescriptorSetLayout,
                 FrameOutput output = {});
    ~VulkanFrames();
    VkDeviceSize targetBytes() const noexcept;
    VulkanFrames(const VulkanFrames&) = delete;
    VulkanFrames& operator=(const VulkanFrames&) = delete;

    Status init(VkExtent2D, PresentMode);
    Status acquire(VkExtent2D, PresentMode, const FrameStyle*);
    bool ready() const noexcept { return image_.has_value(); }
    Status record(WindowId, std::span<const Quad>, const std::shared_ptr<const TextureBatch>&, bool upload, const FrameStyle*,
                  GpuProfile::Request profile = {});
    Status present();
    GraphicsInfo info() const noexcept { return info_; }
    PresentMode activePresentMode() const noexcept { return display_.activeMode; }

private:
    struct Frame;
    const JobService& jobs_;
    const std::uint32_t& msaaSamples_;
    detail::DispatchPolicy recording_{std::max<std::size_t>(1, jobs_.workerCount)};
    std::size_t workload_{};
    const VulkanDevice& gpu_;
    Presentation display_;
    VkDescriptorSetLayout textureLayout_;
    GraphicsInfo info_{GraphicsBackend::Vulkan};
    std::array<std::unique_ptr<Frame>, 2> frames_;
    SpritePacking overlayPacking_;
    VkSemaphore timeline_{};
    std::uint64_t submitted_{};
    std::unique_ptr<Pipeline> pipeline_;
    std::array<std::unique_ptr<vulkan::WindowPass>, 2> outputs_;
    std::unique_ptr<PostProcess> post_;
    std::unique_ptr<GraphTargets> graph_;
    struct Target {
        VkFramebuffer framebuffer{};
        Attachment depth;
        Attachment color;
    };
    VkFormat depthFormat_ = VK_FORMAT_UNDEFINED;
    VkFormat colorFormat_ = VK_FORMAT_UNDEFINED;
    VkSampleCountFlagBits samples_ = VK_SAMPLE_COUNT_1_BIT;
    std::vector<Target> targets_;
    VkExtent2D requested_{};
    PresentMode requestedMode_ = PresentMode::Fifo;
    std::optional<std::uint32_t> image_;
    bool dirty_ = true;
    bool continuousSuboptimal_ = false;

    auto activeFrames() noexcept {
        return std::span{frames_}.first(display_.embedded ? 1u : frames_.size());
    }
    Frame& currentFrame() noexcept {
        const auto slots = activeFrames();
        return *slots[submitted_ % slots.size()];
    }
    void clearTargets() noexcept;
    Result<vulkan::WindowPass*> outputPass(bool depth);
    Status selectAttachments(bool effects, bool hdr);
    Status resize(VkExtent2D, PresentMode, const FrameStyle*);
    Status submit(Frame&, VkSemaphore signal);
};

}
