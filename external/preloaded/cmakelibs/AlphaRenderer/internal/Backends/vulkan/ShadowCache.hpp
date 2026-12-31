#pragma once

#include "Presentation.hpp"
#include <Alpha/Contracts/Asset.hpp>
#include <functional>
#include <memory>
#include <span>
#include <vector>

namespace Alpha::Engine::Render {

struct MeshBuffer;
struct ShadowPlan;
struct ShadowMask;
struct ShadowSkin;
struct MaterialLayout;

namespace vulkan {

// One atlas per lighting plan, shared by all windows on the graphics queue.
class ShadowCache final {
    struct Pass;
    struct Atlas;
    const VulkanDevice& gpu_;
    std::shared_ptr<Pass> pass_;
    std::vector<std::shared_ptr<Atlas>> previous_;

public:
    using Resolve = std::function_ref<Result<MeshBuffer*>(const Asset<Model>&)>;
    using ResolveMask = std::function_ref<Result<VkDescriptorSet>(const ShadowMask&)>;
    struct Skin {
        VkBuffer attributes;
        std::uint32_t group,offset;
    };
    using ResolveSkin = std::function_ref<Result<Skin>(const ShadowSkin&,const std::shared_ptr<MaterialLayout>&)>;
    struct Batch {
        std::vector<std::shared_ptr<Atlas>> atlases;
        std::span<const VkDescriptorSet> sets;
        bool dirty{};
        void record(VkCommandBuffer) const;
    };

    explicit ShadowCache(const VulkanDevice& gpu) : gpu_(gpu) {}
    Result<VkImageView> bind(Batch&, const ShadowPlan&, VkDescriptorSetLayout, Resolve, ResolveMask, ResolveSkin);
    void finish(const Batch& batch) { previous_ = batch.atlases; }
    VkDeviceSize bytes() const noexcept;
};

}
}
