#pragma once

#include "Presentation.hpp"
#include <Alpha/Contracts/Asset.hpp>
#include <functional>
#include <memory>
#include <vector>

namespace Alpha::Engine::Render {

struct MeshBuffer;
struct ShadowPlan;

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
    struct Batch {
        std::vector<std::shared_ptr<Atlas>> atlases;
        bool dirty{};
        void record(VkCommandBuffer) const;
    };

    explicit ShadowCache(const VulkanDevice& gpu) : gpu_(gpu) {}
    Result<VkImageView> bind(Batch&, const ShadowPlan&, Resolve);
    void finish(const Batch& batch) { previous_ = batch.atlases; }
    VkDeviceSize bytes() const noexcept;
};

}
}
