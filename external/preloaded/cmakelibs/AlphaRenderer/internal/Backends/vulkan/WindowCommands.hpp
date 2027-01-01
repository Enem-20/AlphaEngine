#pragma once

#include "SpriteStream.hpp"
#include "Textures.hpp"

namespace Alpha::Engine::Render::vulkan {

// One frame slot and one render pass. Cache only self-contained, built-in
// sprite draws. Vertex contents may change after the slot's fence signals.
class WindowCommands {
    struct Draw {
        VkDescriptorSet texture;
        std::uint32_t instance, count;
        MaterialBlend blend;
        bool triangle;
        bool operator==(const Draw&) const = default;
    };
    std::vector<Draw> draws_;
    std::vector<std::weak_ptr<SampledImage>> images_;
    // Updating a descriptor set invalidates recorded commands. Pin this
    // page until the commands are dropped, even after the frame fence.
    std::shared_ptr<const IndexedImages> table_;
    std::vector<VkCommandBuffer> commands_;
    std::array<float, 4> background_{};
    std::uint64_t allocation_{};

    // Weak references detect descriptor handle recycling without pinning images.
    bool matchOrReplace(std::span<const Quad> quads, const SpriteStream& stream, const TextureBatch& textures,
                        const std::array<float, 4>& background, std::size_t targets) {
        const auto runs = stream.draws().runs();
        const auto draw = [&](const DrawRun& run) {
            const auto& q = quads[run.first];
            return Draw{textures.descriptors()[run.first], run.instance, run.count, q.blend, q.triangle};
        };
        if (targets == commands_.size() && background == background_ && allocation_ == stream.allocation() &&
            table_ == textures.indexedTable() &&
            std::ranges::equal(draws_, runs, {}, {}, draw) &&
            std::ranges::none_of(images_, [](const auto& image) { return image.expired(); })) return true;

        clear();
        commands_.resize(targets);
        background_ = background;
        table_ = textures.indexedTable();
        allocation_ = stream.allocation();
        draws_.reserve(runs.size());
        for (const auto& run : runs) draws_.push_back(draw(run));
        const auto images = textures.images();
        images_.assign(images.begin(), images.end());
        return false;
    }

public:
    struct Plan {
        VkCommandBuffer recorded{};
        bool reusable{};
        bool reset = true;
    };

    void clear() {
        commands_.clear();
        draws_.clear();
        images_.clear();
        table_.reset();
    }

    static bool simplePass(const TextureBatch& textures) {
        return !textures.needsVariants() && !textures.hasTransfers();
    }

    Plan select(bool singlePass, std::span<const Quad> quads, const SpriteStream& stream,
                const TextureBatch& textures, const std::array<float, 4>& background,
                std::size_t targets, std::size_t image) {
        if (!singlePass || stream.draws().overlays().empty() ||
            !simplePass(textures) || image >= targets) {
            clear();
            return {};
        }
        // All framebuffers in this slot share one pool. Reset it only on
        // signature changes, never when acquiring another swapchain image.
        const bool same = matchOrReplace(quads, stream, textures, background, targets);
        return {commands_[image], true, !same};
    }

    void store(std::size_t image, VkCommandBuffer command) { commands_[image] = command; }
};

}
