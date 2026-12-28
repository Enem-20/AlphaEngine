#pragma once

#include <Alpha/Contracts/Result.hpp>
#include <Alpha/Contracts/Material.hpp>
#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <map>
#include <vector>
#include <vulkan/vulkan.h>

namespace Alpha::Engine::Render {

bool isSrgb(VkFormat format) noexcept;
struct Quad;
class TextureBatch;

class Pipeline {
    struct Key {
        std::uint64_t version{};
        bool mesh{}, world{};
        MaterialBlend blend{};
        RasterState state{};
        auto operator<=>(const Key&) const = default;
    };
    struct Program;

public:
    struct DrawRange { std::size_t first, end; };
    struct Batch {
        std::vector<std::shared_ptr<Program>> retained;
        std::vector<VkPipeline> draws;
        std::size_t first{};

        VkPipeline& operator[](std::size_t index) { return draws[index - first]; }
        VkPipeline operator[](std::size_t index) const { return draws[index - first]; }
    };
    static constexpr std::uint32_t parameterOffset = 80;
    static constexpr std::uint32_t parameterBytes = 48;

    explicit Pipeline(VkDevice device) : device_(device) {}
    static Status colorPass(VkDevice, VkFormat, VkRenderPass&);
    static Status makeLayout(VkDevice, std::span<const VkDescriptorSetLayout>, VkPipelineLayout&);
    Status init(VkFormat format, VkDescriptorSetLayout textures, VkFormat depth,
                VkSampleCountFlagBits samples, bool offscreen, bool sprites = true);
    Status ensureSprites();
    Status makeEffect(VkFormat, VkRenderPass, VkPipelineLayout, std::span<const std::uint32_t>, VkPipeline&) const;
    Status prepare(std::span<const Quad>, const TextureBatch&, Batch&, std::span<const DrawRange> = {});
    ~Pipeline();
    Pipeline(const Pipeline&) = delete;
    Pipeline& operator=(const Pipeline&) = delete;

    VkRenderPass renderPass{};
    VkPipelineLayout layout{};
    VkPipeline sprite(std::size_t blend) const noexcept { return sprites_[blend]; }

private:
    VkDevice device_;
    VkFormat format_{};
    VkSampleCountFlagBits samples_ = VK_SAMPLE_COUNT_1_BIT;
    bool stencil_{};
    std::array<VkPipeline, 3> sprites_{};
    std::uint64_t generation_{};
    std::map<Key, std::shared_ptr<Program>> programs_;
};

}
