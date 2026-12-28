#pragma once

#include "Attachment.hpp"
#include "MappedBuffer.hpp"
#include "../RenderTypes.hpp"
#include <optional>

namespace Alpha::Engine::Render::vulkan {

class EmbeddedFrame {
    const VulkanDevice& gpu_;
    FrameOutput output_;
    Attachment color_;
    std::optional<MappedBuffer> pixels_;
    VkExtent2D size_{};

public:
    static constexpr auto format = VK_FORMAT_R8G8B8A8_UNORM;

    EmbeddedFrame(const VulkanDevice& gpu, FrameOutput output)
        : gpu_(gpu), output_(output) {}
    ~EmbeddedFrame() { color_.destroy(gpu_.device); }

    VkImageView view() const { return color_.view; }

    Status resize(VkExtent2D size) {
        if (!size.width || !size.height || size.width > FrameOutput::maxWidth || size.height > FrameOutput::maxHeight)
            return fail("Invalid embedded framebuffer size");
        color_.destroy(gpu_.device);
        size_ = size;
        constexpr auto usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT |
                               VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
        auto status = color_.create(gpu_, size, format, VK_SAMPLE_COUNT_1_BIT, usage, VK_IMAGE_ASPECT_COLOR_BIT);
        if (!status || !output_.publish) return status;
        VkPhysicalDeviceMemoryProperties memory{};
        vkGetPhysicalDeviceMemoryProperties(gpu_.physical, &memory);
        const auto bytes = VkDeviceSize{size.width} * size.height * 4;
        if (!pixels_ || !pixels_->fits(bytes)) pixels_.emplace(gpu_.device);
        return pixels_->reserve(memory, bytes, VK_BUFFER_USAGE_TRANSFER_DST_BIT);
    }

    void record(VkCommandBuffer command) const {
        if (!output_.publish) return;
        const VkImageMemoryBarrier ready{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER, nullptr,
            VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT,
            VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
            VK_QUEUE_FAMILY_IGNORED, VK_QUEUE_FAMILY_IGNORED, color_.image, {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1}};
        vkCmdPipelineBarrier(command, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
                             0, 0, nullptr, 0, nullptr, 1, &ready);
        const VkBufferImageCopy copy{0, 0, 0, {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}, {}, {size_.width, size_.height, 1}};
        vkCmdCopyImageToBuffer(command, color_.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, pixels_->buffer(), 1, &copy);
        const VkMemoryBarrier visible{VK_STRUCTURE_TYPE_MEMORY_BARRIER, nullptr,
            VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_HOST_READ_BIT};
        vkCmdPipelineBarrier(command, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT,
                             0, 1, &visible, 0, nullptr, 0, nullptr);
    }

    void publish() const {
        if (output_.publish)
            output_.publish(output_.context, reinterpret_cast<const std::uint8_t*>(pixels_->data()),
                            size_.width, size_.height, false);
    }
};

}
