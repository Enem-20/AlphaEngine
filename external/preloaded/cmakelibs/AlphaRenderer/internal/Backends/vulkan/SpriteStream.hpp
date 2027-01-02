#pragma once

#include "MappedBuffer.hpp"
#include "InstanceUpload.hpp"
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
    bool visibility_{};

    void append(std::span<const Quad> quads, std::span<const VkDescriptorSet> images,
                std::uint32_t first, std::uint32_t limit) {
        while (first < limit) {
            const auto& quad = quads[first];
            auto end = first + 1;
            if (!quad.mesh && !quad.shader)
                while (end < limit && compatibleSprites(quad, quads[end], images[first], images[end])) ++end;
            const bool mesh = instanceMesh(quad);
            if (mesh) {
                visibility_ |= quad.gpuVisibility != nullptr;
                while (end < limit && images[first] == images[end] &&
                       quad.gpuVisibility == quads[end].gpuVisibility && compatibleMeshInstances(quad, quads[end])) ++end;
            }
            runs_.push_back({first, mesh ? meshes_ : sprites_, end - first});
            if (mesh) meshes_ += end - first;
            if (!quad.mesh) sprites_ += end - first;
            first = end;
        }
    }

public:
    Status build(std::span<const Quad> quads, std::span<const VkDescriptorSet> images, OverlayRange ui) {
        runs_.clear();
        visibility_ = false;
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
    bool visibility() const noexcept { return visibility_; }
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
    bool storage_;
    DrawList draws_;
    SpriteUpload upload_;
    InstanceUpload persistent_;
    std::uint64_t allocation_{};

public:
    static constexpr std::uint32_t binding = 2;
    static constexpr std::uint32_t meshBinding = 3;
    static constexpr std::uint32_t indexBinding = 4;
    VkDeviceSize meshOffset() const { return VkDeviceSize(draws_.sprites()) * sizeof(SpriteInstance); }
    VkDeviceSize indexOffset() const { return meshOffset() + VkDeviceSize(draws_.meshes()) * sizeof(MeshInstance); }
    static constexpr std::uint32_t scaleOffset = 64;

    explicit SpriteStream(VkDevice device, bool storage = false) : buffer_(device), storage_(storage) {}
    bool storage() const noexcept { return storage_; }
    VkBuffer buffer() const { return buffer_.buffer(); }
    std::uint64_t allocation() const { return allocation_; }
    const DrawList& draws() const { return draws_; }
    Status prepare(VkPhysicalDevice gpu, std::span<const Quad> quads, std::span<const VkDescriptorSet> images,
                   OverlayRange ui, SpritePacking& packing, std::span<const std::uint32_t> indices = {}) {
        if (!indices.empty() && indices.size() != quads.size()) return fail("Mismatched Vulkan texture indices");
        if (auto status = draws_.build(quads, images, ui); !status) return status;
        const auto bytes = indexOffset() + (indices.empty() ? 0 :
            VkDeviceSize(draws_.sprites() + draws_.meshes()) * sizeof(std::uint32_t));
        if (!bytes) return {};
        if (bytes > SIZE_MAX) return fail("Vulkan sprite buffer overflow");
        if (bytes > buffer_.capacity()) {
            ++allocation_;
            upload_.invalidate();
            persistent_.invalidate();
            VkPhysicalDeviceMemoryProperties memory{};
            vkGetPhysicalDeviceMemoryProperties(gpu, &memory);
            const auto size = std::min<VkDeviceSize>(SIZE_MAX, std::max(bytes, buffer_.capacity() + buffer_.capacity() / 2));
            const auto usage = VK_BUFFER_USAGE_VERTEX_BUFFER_BIT | (storage_ ? VK_BUFFER_USAGE_STORAGE_BUFFER_BIT : 0u);
            if (auto status = buffer_.reserve(memory, size, usage); !status) return status;
        }
        auto* out = buffer_.data();
        if (ui.sceneEnd == quads.size()) {
            if (draws_.sprites() == quads.size()) {
                upload_.invalidate();
                persistent_.update<SpriteInstance>(out, quads.size(), indices,
                    [&](std::size_t i) { return SpriteInstance(quads[i]); });
                return {};
            }
            if (draws_.meshes() == quads.size()) {
                upload_.invalidate();
                persistent_.update<MeshInstance>(out, quads.size(), indices, [&](std::size_t i) {
                    const auto& item = quads[i];
                    const auto& mesh = *item.mesh;
                    return meshInstance(item, {mesh.rowX, mesh.rowY, mesh.rowW, item.color, item.uv});
                });
                return {};
            }
        }
        persistent_.invalidate();
        auto* meshData = out + meshOffset();
        // Match the two independent firstInstance counters. An overlay can
        // skip an arbitrary range belonging to another window.
        if (!indices.empty()) {
            auto* sprite = out + indexOffset();
            auto* mesh = sprite + VkDeviceSize(draws_.sprites()) * sizeof(std::uint32_t);
            const auto write = [&](std::size_t first, std::size_t end) {
                for (auto i = first; i < end; ++i) {
                    if (quads[i].mesh && !instanceMesh(quads[i])) continue;
                    auto& dest = quads[i].mesh ? mesh : sprite;
                    std::memcpy(dest, &indices[i], sizeof(indices[i]));
                    dest += sizeof(indices[i]);
                }
            };
            write(0, ui.sceneEnd);
            write(ui.first, ui.end);
        }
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
