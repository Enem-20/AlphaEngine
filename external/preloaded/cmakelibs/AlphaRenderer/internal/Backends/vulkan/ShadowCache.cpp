#include "ShadowCache.hpp"
#include "Attachment.hpp"
#include "Pipeline.hpp"
#include "Textures.hpp"
#include "../ShadowPlan.hpp"

namespace Alpha::Engine::Render::vulkan {
namespace {

constexpr VkImageUsageFlags usage = VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
constexpr auto sampled = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;

Status createPass(VkDevice device, VkFormat format, bool preserve, VkRenderPass& pass) {
    const VkAttachmentDescription depth{0, format, VK_SAMPLE_COUNT_1_BIT,
        preserve ? VK_ATTACHMENT_LOAD_OP_LOAD : VK_ATTACHMENT_LOAD_OP_CLEAR, VK_ATTACHMENT_STORE_OP_STORE,
        VK_ATTACHMENT_LOAD_OP_DONT_CARE, VK_ATTACHMENT_STORE_OP_DONT_CARE,
        preserve ? sampled : VK_IMAGE_LAYOUT_UNDEFINED, sampled};
    const VkAttachmentReference reference{0, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL};
    VkSubpassDescription subpass{};
    subpass.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
    subpass.pDepthStencilAttachment = &reference;

    // All windows submit on the same queue. Wait for earlier readers before
    // overwriting the atlas, and make the new depths visible to later windows.
    constexpr auto tests = VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT;
    constexpr auto fragment = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
    constexpr auto write = VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
    const VkSubpassDependency dependencies[]{
        {VK_SUBPASS_EXTERNAL, 0, fragment | tests, tests, VK_ACCESS_SHADER_READ_BIT | write,
         VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT | write, 0},
        {0, VK_SUBPASS_EXTERNAL, tests, fragment, write, VK_ACCESS_SHADER_READ_BIT, 0}};
    const VkRenderPassCreateInfo info{VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO, nullptr, 0, 1, &depth,
                                       1, &subpass, 2, dependencies};
    return createHandle(pass, "Create shadow render pass", vkCreateRenderPass, device, &info);
}

}

struct ShadowCache::Pass {
    VkDevice device;
    VkFormat format{};
    VkExtent2D limit{};
    VkRenderPass clear{}, load{};
    VkPipelineLayout layout{};
    VkPipeline pipeline{}, cutout{};
    std::shared_ptr<MaterialLayout> skinLayout;
    VkPipeline skinned[2]{};

    VkPipelineCache cache{};
    explicit Pass(const VulkanDevice& gpu) : device(gpu.device), cache(gpu.pipelineCache.get()) {}
    Pass(const Pass&) = delete;
    Pass& operator=(const Pass&) = delete;
    ~Pass() {
        for (auto item:skinned) vkDestroyPipeline(device,item,nullptr);
        vkDestroyPipeline(device, cutout, nullptr);
        vkDestroyPipeline(device, pipeline, nullptr);
        vkDestroyPipelineLayout(device, layout, nullptr);
        vkDestroyRenderPass(device, load, nullptr);
        vkDestroyRenderPass(device, clear, nullptr);
    }

    Status init(VkPhysicalDevice physical, VkDescriptorSetLayout textures) {
        VkPhysicalDeviceProperties props{};
        vkGetPhysicalDeviceProperties(physical, &props);
        for (auto candidate : {VK_FORMAT_D32_SFLOAT, VK_FORMAT_D16_UNORM}) {
            VkImageFormatProperties image{};
            const auto status = vkGetPhysicalDeviceImageFormatProperties(physical, candidate, VK_IMAGE_TYPE_2D,
                VK_IMAGE_TILING_OPTIMAL, usage, 0, &image);
            if (status == VK_ERROR_FORMAT_NOT_SUPPORTED) continue;
            if (auto result = check(status, "Query shadow depth format"); !result) return result;
            if (!(image.sampleCounts & VK_SAMPLE_COUNT_1_BIT)) continue;
            format = candidate;
            limit = {std::min(props.limits.maxFramebufferWidth, image.maxExtent.width),
                     std::min(props.limits.maxFramebufferHeight, image.maxExtent.height)};
            break;
        }
        if (!format) return fail("No sampled Vulkan depth format for shadows");
        if (auto s = createPass(device, format, false, clear); !s) return s;
        if (auto s = createPass(device, format, true, load); !s) return s;
        if (auto s = Pipeline::makeLayout(device, {&textures, 1}, layout); !s) return s;
        return Pipeline::makeShadow(device, cache, clear, layout, pipeline);
    }

    Status skin(VkDescriptorSetLayout textures,bool masked) {
        if (!skinLayout) {
            auto candidate=std::make_shared<MaterialLayout>(device);
            ShaderProgram palette;
            palette.uniformWords=1; // One dynamic buffer, with per-draw range.
            if (auto s=candidate->init(textures,palette); !s) return s;
            skinLayout=std::move(candidate);
        }
        if (skinned[masked]) return {};
        return Pipeline::makeShadow(device, cache, clear,skinLayout->pipeline,skinned[masked],masked,true);
    }
};

struct ShadowCache::Atlas {
    std::shared_ptr<Pass> pass;
    std::uint64_t id;
    VkExtent2D extent;
    unsigned side;
    Attachment depth;
    VkFramebuffer framebuffer{};
    std::vector<std::uint64_t> versions;

    struct Tile {
        VkRect2D rect;
        std::size_t index, end;
        std::uint64_t version;
    };
    struct Draw {
        const MeshBuffer* mesh;
        std::array<std::array<float, 4>, 4> transform;
        unsigned mask, skin;
    };
    struct Mask {
        VkDescriptorSet image;
        std::array<float, 4> uv;
        std::array<float, 2> alpha;
    };
    std::vector<Mask> masks;
    std::vector<Skin> skins;
    std::vector<Tile> changes;
    std::vector<Draw> draws;
    std::vector<const MeshBuffer*> models;

    Atlas(const std::shared_ptr<Pass>& program, const ShadowPlan& plan)
        : pass(program), id(plan.id), extent{plan.side * plan.columns, plan.side * plan.rows}, side(plan.side) {}
    Atlas(const Atlas&) = delete;
    Atlas& operator=(const Atlas&) = delete;
    ~Atlas() {
        vkDestroyFramebuffer(pass->device, framebuffer, nullptr);
        depth.destroy(pass->device);
    }

    Status init(const VulkanDevice& gpu) {
        auto status = depth.create(gpu, extent, pass->format, VK_SAMPLE_COUNT_1_BIT, usage, VK_IMAGE_ASPECT_DEPTH_BIT);
        if (!status) return status;
        const VkFramebufferCreateInfo info{VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO, nullptr, 0,
            pass->clear, 1, &depth.view, extent.width, extent.height, 1};
        return createHandle(framebuffer, "Create shadow framebuffer", vkCreateFramebuffer, gpu.device, &info);
    }

    Status prepare(const ShadowPlan& plan, Resolve resolve, ResolveMask resolveMask, ResolveSkin resolveSkin) {
        // Retain off-camera casters in the ordinary mesh cache even while their
        // tiles are unchanged. Draws index this plan's unique model table.
        models.clear();
        models.reserve(plan.models.size());
        for (const auto& model : plan.models) {
            auto mesh = resolve(model);
            if (!mesh) return std::unexpected(std::move(mesh).error());
            models.push_back(*mesh);
        }
        masks.clear();
        masks.reserve(plan.masks.size());
        for (const auto& mask : plan.masks) {
            auto image = resolveMask(mask);
            if (!image) return std::unexpected(std::move(image).error());
            masks.push_back({*image, mask.uv, mask.alpha});
        }
        changes.clear();
        draws.clear();
        skins.clear();
        skins.resize(plan.skins.size());
        const auto count = versions.size();
        versions.resize(plan.tiles.size());
        for (std::size_t i = 0; i < plan.tiles.size(); ++i) {
            const auto& tile = plan.tiles[i];
            if (i < count && versions[i] == tile.version) continue;
            for (const auto& draw : tile.draws) {
                const auto* mesh = models[draw.modelIndex];
                if (draw.skin && !skins[draw.skin-1].attributes) {
                    auto binding=resolveSkin(plan.skins[draw.skin-1],pass->skinLayout);
                    if (!binding) return std::unexpected(std::move(binding).error());
                    skins[draw.skin-1]=*binding;
                }
                draws.push_back({mesh, {draw.rowX, draw.rowY, draw.rowW, draw.rowDepth}, draw.mask, draw.skin});
            }
            const VkOffset2D origin{static_cast<int>(i % plan.columns * side), static_cast<int>(i / plan.columns * side)};
            changes.push_back({{origin, {side, side}}, i, draws.size(), tile.version});
        }
        return {};
    }

    void record(VkCommandBuffer cmd,std::span<const VkDescriptorSet> sets) {
        if (changes.empty()) return;
        const bool full = changes.size() == versions.size();
        VkClearValue value{};
        value.depthStencil = {1.f, 0};
        const VkRenderPassBeginInfo begin{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO, nullptr,
            full ? pass->clear : pass->load, framebuffer, {{0, 0}, extent}, 1, &value};
        vkCmdBeginRenderPass(cmd, &begin, VK_SUBPASS_CONTENTS_INLINE);
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pass->pipeline);
        VkBuffer bound{};
        VkDescriptorSet texture{};
        bool cutout{},skinned{};
        unsigned palette{};
        std::size_t next{};
        for (const auto& [rect, index, end, version] : changes) {
            versions[index] = version;
            if (!full) {
                const VkClearAttachment clear{VK_IMAGE_ASPECT_DEPTH_BIT, 0, value};
                const VkClearRect region{rect, 0, 1};
                vkCmdClearAttachments(cmd, 1, &clear, 1, &region);
            }
            if (next == end) continue;
            const auto size = static_cast<float>(side);
            const VkViewport viewport{float(rect.offset.x), float(rect.offset.y), size, size, 0, 1};
            vkCmdSetViewport(cmd, 0, 1, &viewport);
            vkCmdSetScissor(cmd, 0, 1, &rect);
            for (; next < end; ++next) {
                const auto& [mesh, transform, mask, skin] = draws[next];
                if (bound != mesh->buffer) {
                    constexpr VkDeviceSize zero{};
                    bound = mesh->buffer;
                    vkCmdBindVertexBuffers(cmd, 0, 1, &bound, &zero);
                    vkCmdBindIndexBuffer(cmd, bound, mesh->indexOffset, VK_INDEX_TYPE_UINT32);
                }
                if (cutout != bool(mask) || skinned != bool(skin)) {
                    cutout = mask != 0;
                    skinned = skin != 0;
                    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS,
                                      skinned ? pass->skinned[cutout] : cutout ? pass->cutout : pass->pipeline);
                }
                if (skin && skin!=palette) {
                    const auto& binding=skins[skin-1];
                    constexpr VkDeviceSize zero{};
                    vkCmdBindVertexBuffers(cmd,1,1,&binding.attributes,&zero);
                    vkCmdBindDescriptorSets(cmd,VK_PIPELINE_BIND_POINT_GRAPHICS,pass->skinLayout->pipeline,
                                            1,1,&sets[binding.group],1,&binding.offset);
                    palette=skin;
                }
                if (mask) {
                    const auto& binding = masks[mask - 1];
                    if (texture != binding.image) {
                        texture = binding.image;
                        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pass->layout, 0, 1, &texture, 0, nullptr);
                    }
                    static_assert(sizeof(transform) + sizeof(binding.uv) == Pipeline::parameterOffset);
                    vkCmdPushConstants(cmd, pass->layout, VK_SHADER_STAGE_VERTEX_BIT, sizeof(transform),
                                       sizeof(binding.uv), binding.uv.data());
                    vkCmdPushConstants(cmd, pass->layout, VK_SHADER_STAGE_FRAGMENT_BIT, Pipeline::parameterOffset,
                                       sizeof(binding.alpha), binding.alpha.data());
                }
                vkCmdPushConstants(cmd, pass->layout, VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof(transform), transform.data());
                vkCmdDrawIndexed(cmd, mesh->indexCount, 1, 0, 0, 0);
            }
        }
        vkCmdEndRenderPass(cmd);
        // Only the first output records these commands. The batch retains the
        // Vulkan resources until all outputs finish, but no CPU draws are needed.
        changes.clear();
        draws.clear();
        models.clear();
        masks.clear();
        skins.clear();
    }
};

Result<VkImageView> ShadowCache::bind(Batch& batch, const ShadowPlan& plan, VkDescriptorSetLayout textures,
                                     Resolve resolve, ResolveMask resolveMask, ResolveSkin resolveSkin) {
    for (const auto& atlas : batch.atlases)
        if (atlas->id == plan.id) return atlas->depth.view;
    if (!pass_) {
        auto pass = std::make_shared<Pass>(gpu_);
        if (auto status = pass->init(gpu_.physical, textures); !status) return std::unexpected(std::move(status).error());
        pass_ = std::move(pass);
    }
    if (!plan.masks.empty() && !pass_->cutout) {
        auto status = Pipeline::makeShadow(pass_->device, pass_->cache, pass_->clear, pass_->layout, pass_->cutout, true);
        if (!status) return std::unexpected(std::move(status).error());
    }
    if (!plan.skins.empty()) {
        if (auto s=pass_->skin(textures,false); !s) return std::unexpected(std::move(s).error());
        if (!plan.masks.empty()) {
            if (auto s=pass_->skin(textures,true); !s) return std::unexpected(std::move(s).error());
        }
    }
    if (!plan.side || plan.tiles.empty() || plan.columns > pass_->limit.width / plan.side ||
        plan.rows > pass_->limit.height / plan.side || plan.tiles.size() > std::uint64_t(plan.columns) * plan.rows)
        return fail("Invalid or oversized Vulkan shadow atlas");
    std::shared_ptr<Atlas> atlas;
    for (const auto& last : previous_) {
        if (last->id == plan.id && last->side == plan.side && last->extent.width == plan.side * plan.columns &&
            last->extent.height == plan.side * plan.rows) {
            atlas = last;
            break;
        }
    }
    if (!atlas) {
        atlas = std::make_shared<Atlas>(pass_, plan);
        if (auto status = atlas->init(gpu_); !status) return std::unexpected(std::move(status).error());
    }
    if (auto status = atlas->prepare(plan, resolve, resolveMask, resolveSkin); !status)
        return std::unexpected(std::move(status).error());
    batch.dirty |= !atlas->changes.empty();
    batch.atlases.push_back(atlas);
    return atlas->depth.view;
}

void ShadowCache::Batch::record(VkCommandBuffer cmd) const {
    for (const auto& atlas : atlases) atlas->record(cmd,sets);
}

VkDeviceSize ShadowCache::bytes() const noexcept {
    VkDeviceSize total{};
    for (const auto& atlas : previous_) total += atlas->depth.bytes;
    return total;
}

}
