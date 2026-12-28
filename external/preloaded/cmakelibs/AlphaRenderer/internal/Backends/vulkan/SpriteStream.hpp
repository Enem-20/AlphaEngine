#pragma once

#include "MappedBuffer.hpp"
#include "../MeshBatch.hpp"
#include "../SpritePacking.hpp"
#include <cstring>
#include <optional>

namespace Alpha::Engine::Render::vulkan {

struct DrawRun {
    std::uint32_t first, instance, count;
};

class DrawList {
    std::vector<DrawRun> runs_;
    std::uint32_t sprites_{}, meshes_{}, sceneEnd_{}, size_{};
    std::size_t sceneRuns_{};

    void append(std::span<const Quad> quads, std::span<const VkDescriptorSet> images,
                std::uint32_t first, std::uint32_t limit) {
        while (first < limit) {
            const auto& quad = quads[first];
            auto end = first + 1;
            if (!quad.mesh && !quad.shader)
                while (end < limit && compatibleSprites(quad, quads[end], images[first], images[end])) ++end;
            const bool mesh = instanceMesh(quad);
            if (mesh)
                while (end < limit && compatibleMeshes(quad, quads[end], images[first], images[end])) ++end;
            runs_.push_back({first, mesh ? meshes_ : sprites_, end - first});
            if (mesh) meshes_ += end - first;
            if (!quad.mesh) sprites_ += end - first;
            first = end;
        }
    }

public:
    Status build(std::span<const Quad> quads, std::span<const VkDescriptorSet> images, OverlayRange ui) {
        runs_.clear();
        sceneRuns_ = meshes_ = sprites_ = sceneEnd_ = size_ = 0;
        if (quads.size() > UINT32_MAX || images.size() != quads.size() ||
            ui.sceneEnd > ui.first || ui.first > ui.end || ui.end > quads.size())
            return fail("Invalid Vulkan draw list");
        sceneEnd_ = static_cast<std::uint32_t>(ui.sceneEnd);
        size_ = static_cast<std::uint32_t>(ui.end);
        append(quads, images, 0, sceneEnd_);
        sceneRuns_ = runs_.size();
        append(quads, images, static_cast<std::uint32_t>(ui.first), size_);
        return {};
    }
    Status build(std::span<const Quad> quads, std::span<const VkDescriptorSet> images) {
        return build(quads, images, {quads.size(), quads.size(), quads.size()});
    }
    std::span<const DrawRun> overlays() const { return runs().subspan(sceneRuns_); }
    std::uint32_t meshes() const { return meshes_; }
    std::uint32_t sprites() const { return sprites_; }
    std::span<const DrawRun> runs() const { return runs_; }
    std::optional<std::size_t> offset(std::size_t first) const {
        if (first == size_) return runs_.size();
        if (!first) return 0;
        if (first == sceneEnd_) return sceneRuns_;
        const auto it = std::ranges::lower_bound(runs_, first, {}, &DrawRun::first);
        if (it == runs_.end() || it->first != first) return {};
        return it - runs_.begin();
    }
};

class SpriteStream {
    MappedBuffer buffer_;
    DrawList draws_;
    SpriteUpload upload_;
    std::uint64_t allocation_{};

public:
    static constexpr std::uint32_t binding = 2;
    static constexpr std::uint32_t meshBinding = 3;
    VkDeviceSize meshOffset() const { return VkDeviceSize(draws_.sprites()) * sizeof(SpriteInstance); }
    static constexpr std::uint32_t scaleOffset = 64;

    explicit SpriteStream(VkDevice device) : buffer_(device) {}
    VkBuffer buffer() const { return buffer_.buffer(); }
    std::uint64_t allocation() const { return allocation_; }
    const DrawList& draws() const { return draws_; }
    Status prepare(VkPhysicalDevice gpu, std::span<const Quad> quads, std::span<const VkDescriptorSet> images,
                   OverlayRange ui, SpritePacking& packing) {
        if (auto status = draws_.build(quads, images, ui); !status) return status;
        const auto bytes = meshOffset() + VkDeviceSize(draws_.meshes()) * sizeof(MeshInstance);
        if (!bytes) return {};
        if (bytes > SIZE_MAX) return fail("Vulkan sprite buffer overflow");
        if (bytes > buffer_.capacity()) {
            ++allocation_;
            upload_.invalidate();
            VkPhysicalDeviceMemoryProperties memory{};
            vkGetPhysicalDeviceMemoryProperties(gpu, &memory);
            const auto size = std::min<VkDeviceSize>(SIZE_MAX, std::max(bytes, buffer_.capacity() + buffer_.capacity() / 2));
            if (auto status = buffer_.reserve(memory, size, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT); !status) return status;
        }
        auto* out = buffer_.data();
        auto* meshData = out + meshOffset();
        const auto pack = [&](std::span<const Quad> visible) {
            for (const auto& quad : visible) {
                if (quad.mesh) {
                    if (instanceMesh(quad)) {
                        const auto& mesh = *quad.mesh;
                        const auto value = meshInstance(quad, {mesh.rowX, mesh.rowY, mesh.rowW, quad.color, quad.uv});
                        std::memcpy(meshData, &value, sizeof(value));
                        meshData += sizeof(value);
                    }
                    continue;
                }
                const SpriteInstance value(quad);
                std::memcpy(out, &value, sizeof(value));
                out += sizeof(value);
            }
        };
        pack(quads.first(ui.sceneEnd));
        const auto overlay = quads.subspan(ui.first, ui.end - ui.first);
        // Scene data can overwrite an earlier overlay. Never read back
        // write-combined Vulkan memory or keep an unbounded CPU mirror.
        if (overlay.empty() || overlay.size() > spriteBatchSize || draws_.meshes()) {
            upload_.invalidate();
            pack(overlay);
            return {};
        }
        const auto offset = static_cast<std::size_t>(out - buffer_.data());
        upload_.update(packing.pack(overlay), offset, [&](auto items) {
            std::memcpy(out, items.data(), items.size_bytes());
        });
        return {};
    }
};
}
