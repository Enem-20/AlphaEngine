#pragma once

#include "MappedBuffer.hpp"
#include "../RenderTypes.hpp"
#include <cstring>
#include <optional>

namespace Alpha::Engine::Render::vulkan {

struct SpriteInstance {
    std::array<float, 8> xy;
    std::array<float, 4> color, uv;

    explicit SpriteInstance(const Quad& quad) : xy(quad.xy), color(quad.color), uv(quad.uv) {
        if (!quad.triangle) return;
        const auto a = quad.texCoord(0), b = quad.texCoord(1), c = quad.texCoord(2);
        uv = {a[0], a[1], b[0], b[1]};
        xy[6] = c[0];
        xy[7] = c[1];
    }

    static constexpr std::uint32_t binding = 2;
    static constexpr std::uint32_t scaleOffset = 64;
};
static_assert(sizeof(SpriteInstance) == 64);

struct DrawRun {
    std::uint32_t first, instance, count;
};

class DrawList {
    std::vector<DrawRun> runs_;
    std::uint32_t sprites_{}, size_{};

    static bool compatible(const Quad& a, const Quad& b) {
        return !b.mesh && !b.shader && a.triangle == b.triangle && a.blend == b.blend &&
               a.pass == b.pass && a.overlayWindow == b.overlayWindow && a.state == b.state;
    }

public:
    Status build(std::span<const Quad> quads, std::span<const VkDescriptorSet> images) {
        runs_.clear();
        sprites_ = size_ = 0;
        if (quads.size() > UINT32_MAX || images.size() != quads.size()) return fail("Invalid Vulkan draw list");
        size_ = static_cast<std::uint32_t>(quads.size());
        for (std::uint32_t first = 0; first < quads.size();) {
            const auto& quad = quads[first];
            auto end = first + 1;
            if (!quad.mesh && !quad.shader)
                while (end < quads.size() && images[first] == images[end] && compatible(quad, quads[end])) ++end;
            runs_.push_back({first, sprites_, end - first});
            if (!quad.mesh) sprites_ += end - first;
            first = end;
        }
        return {};
    }
    std::uint32_t sprites() const { return sprites_; }
    std::span<const DrawRun> runs() const { return runs_; }
    std::optional<std::size_t> offset(std::size_t first) const {
        if (first == size_) return runs_.size();
        if (!first) return 0;
        const auto it = std::ranges::lower_bound(runs_, first, {}, &DrawRun::first);
        if (it == runs_.end() || it->first != first) return {};
        return it - runs_.begin();
    }
};

class SpriteStream {
    MappedBuffer buffer_;
    DrawList draws_;

public:
    explicit SpriteStream(VkDevice device) : buffer_(device) {}
    VkBuffer buffer() const { return buffer_.buffer(); }
    const DrawList& draws() const { return draws_; }
    Status prepare(VkPhysicalDevice gpu, std::span<const Quad> quads, std::span<const VkDescriptorSet> images) {
        if (auto status = draws_.build(quads, images); !status) return status;
        if (!draws_.sprites()) return {};
        const VkDeviceSize bytes = VkDeviceSize(draws_.sprites()) * sizeof(SpriteInstance);
        if (bytes > SIZE_MAX) return fail("Vulkan sprite buffer overflow");
        if (bytes > buffer_.capacity()) {
            VkPhysicalDeviceMemoryProperties memory{};
            vkGetPhysicalDeviceMemoryProperties(gpu, &memory);
            const auto size = std::min<VkDeviceSize>(SIZE_MAX, std::max(bytes, buffer_.capacity() + buffer_.capacity() / 2));
            if (auto status = buffer_.reserve(memory, size, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT); !status) return status;
        }
        auto* out = buffer_.data();
        for (const auto& quad : quads) {
            if (quad.mesh) continue;
            const SpriteInstance value(quad);
            std::memcpy(out, &value, sizeof(value));
            out += sizeof(value);
        }
        return {};
    }
};
}
