#pragma once

#include "../SpriteBatch.hpp"
#include <Alpha/Contracts/Result.hpp>
#include <Alpha/Contracts/Material.hpp>
#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <utility>
#include <map>
#include <vector>
#include <vulkan/vulkan.h>

namespace Alpha::Engine::Render {

bool isSrgb(VkFormat format) noexcept;
class TextureBatch;
namespace vulkan { struct DrawRun; }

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
    static constexpr auto spriteVariants = std::to_underlying(MaterialBlend::Opaque) + 1;
    static bool builtInSprite(const Quad& quad) {
        return !quad.shader && !quad.mesh && std::to_underlying(quad.blend) < spriteVariants &&
               sameRasterState(quad.state, {});
    }

    explicit Pipeline(VkDevice device, VkPipelineCache cache = {}) : device_(device), cache_(cache) {}
    static Status colorPass(VkDevice, VkFormat, VkRenderPass&);
    static Status makeShadow(VkDevice, VkPipelineCache, VkRenderPass, VkPipelineLayout, VkPipeline&, bool cutout=false, bool skin=false);
    static Status makeLayout(VkDevice, std::span<const VkDescriptorSetLayout>, VkPipelineLayout&);
    Status init(VkFormat format, VkDescriptorSetLayout textures, VkFormat depth,
                VkSampleCountFlagBits samples, bool offscreen, bool sprites = true);
    Status ensureSprites();
    Status makeEffect(VkFormat, VkRenderPass, VkPipelineLayout, std::span<const std::uint32_t>, VkPipeline&) const;
    Status prepare(std::span<const Quad>, const TextureBatch&, Batch&, std::span<const DrawRange> = {},
                   std::span<const vulkan::DrawRun> = {});
    ~Pipeline();
    Pipeline(const Pipeline&) = delete;
    Pipeline& operator=(const Pipeline&) = delete;

    VkRenderPass renderPass{};
    VkPipelineLayout layout{};
    VkPipelineLayout indexedLayout{};
    VkPipeline sprite(std::size_t blend, bool indexed = false) const noexcept {
        return (indexed ? indexedSprites_ : sprites_)[blend];
    }

private:
    Status ensureIndexedSprites();
    VkDevice device_;
    VkPipelineCache cache_;
    VkFormat format_{};
    VkSampleCountFlagBits samples_ = VK_SAMPLE_COUNT_1_BIT;
    bool stencil_{};
    std::array<VkPipeline, spriteVariants> sprites_{}, indexedSprites_{};
    std::uint64_t generation_{};
    std::map<Key, std::shared_ptr<Program>> programs_;
};

}
