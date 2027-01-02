#pragma once

#include "../RenderTypes.hpp"
#include "MemoryBudget.hpp"
#include <Alpha/Contracts/TextureBlocks.hpp>
#include <cstring>
#include <unordered_map>

namespace Alpha::Engine::Render::vulkan {

using Encoding = TextureEncoding;
constexpr VkFormat textureFormat(Encoding encoding) noexcept {
    switch (encoding) {
    case Encoding::Rgba8: return VK_FORMAT_R8G8B8A8_UNORM;
    case Encoding::Bc1: return VK_FORMAT_BC1_RGB_UNORM_BLOCK;
    case Encoding::Bc3: return VK_FORMAT_BC3_UNORM_BLOCK;
    case Encoding::Etc2: return VK_FORMAT_ETC2_R8G8B8_UNORM_BLOCK;
    }
    return VK_FORMAT_UNDEFINED;
}

// A view into an immutable asset, consumed before prepare() returns. If the
// device lacks this codec, decode only the requested tail into staging.
struct TextureUpload {
    std::span<const std::uint8_t> data;
    Encoding source{}, target{};
    bool write(std::uint8_t* dst, unsigned w, unsigned h, unsigned count) const {
        using namespace texture_levels;
        if (data.empty()) std::memset(dst, 255, 4);
        else if (source == target) std::memcpy(dst, data.data(), data.size());
        else {
            auto rest = data;
            for (unsigned i = 0; i < count; ++i) {
                auto width = extent(w, i), height = extent(h, i);
                auto in = bytes(source, width, height), out = bytes(target, width, height);
                if (!decodeBlocks(rest.first(in), {dst, out}, source, width, height)) return false;
                rest = rest.subspan(in);
                dst += out;
            }
        }
        return true;
    }
};

struct TextureView {
    unsigned height{};
    float zoom{1};
};

class TextureResidency {
public:
    struct Demand {
        TextureHandle handle;
        unsigned width{}, height{}, count{}, first{}, length{};
        Encoding encoding{};
        float scale{};
        bool active{};

        unsigned front() const noexcept {
            using namespace texture_levels;
            return bytes(encoding, extent(width, first), extent(height, first));
        }
        void reduce() noexcept {
            length -= front();
            ++first;
        }
    };

    void init(const VulkanDevice& gpu, const VkPhysicalDeviceMemoryProperties& memory) {
        GpuMemory heaps;
        readMemoryBudget(heaps, gpu, memory);
        const auto local = heaps.budget ? heaps.budget : heaps.capacity;
        budget = gpu.textureBudgetMiB ? std::uint64_t(gpu.textureBudgetMiB) << 20
                                     : std::clamp<std::uint64_t>(local / 8, 1u << 20, 512u << 20);
        auto supported = [&](Encoding encoding) {
            VkFormatProperties properties{};
            vkGetPhysicalDeviceFormatProperties(gpu.physical, textureFormat(encoding), &properties);
            constexpr VkFormatFeatureFlags required =
                VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT | VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT;
            return (properties.optimalTilingFeatures & required) == required;
        };
        bc1_ = gpu.textureBC && supported(Encoding::Bc1);
        bc3_ = gpu.textureBC && supported(Encoding::Bc3);
        etc2_ = gpu.textureETC2 && supported(Encoding::Etc2);
    }

    void begin() noexcept {
        planned_ = false;
        uploaded = 0;
        resident = 0;
        reduced = 0;
    }

    // Lazy: legacy textures don't require a second pass over the draw list.
    const Demand* select(TextureHandle handle, std::span<const Quad> quads, TextureView view,
                         unsigned limit, const auto& images) {
        if (!planned_) {
            if (!plan(quads, view, limit, images)) return nullptr;
            planned_ = true;
        }
        const auto found = requests_.find(handle);
        return found == requests_.end() ? nullptr : &found->second;
    }

    std::uint64_t budget{}, uploaded{}, resident{};
    std::uint32_t reduced{};

private:
    bool bc1_{}, bc3_{}, etc2_{}, planned_{};
    std::unordered_map<TextureHandle, Demand, ResourceHandleHash> requests_;
    std::vector<Demand*> order_;

    Encoding native(Encoding encoding) const noexcept {
        if ((encoding == Encoding::Bc1 && bc1_) || (encoding == Encoding::Bc3 && bc3_) ||
            (encoding == Encoding::Etc2 && etc2_)) return encoding;
        return Encoding::Rgba8;
    }

    static float projected(const Quad& q, TextureView view, const Demand& request) noexcept {
        // Unknown UV programs or geometry without bounds may sample any texel.
        if (q.shader || q.triangle || !q.uv[2] || !q.uv[3]) return 1;
        const float w = std::abs(q.uv[2]) * request.width, h = std::abs(q.uv[3]) * request.height;
        const float zoom = q.overlayWindow ? 1.f : view.zoom;
        if (q.mesh) {
            if (!q.gpuVisibility || !view.height || q.mesh->screen) return 1;
            const auto& [x,y,z] = q.gpuVisibility->half;
            const auto& [cx,cy,cz] = q.gpuVisibility->center;
            auto radius = [&](const auto& row) {
                return std::abs(row[0])*x + std::abs(row[1])*y + std::abs(row[2])*z;
            };
            const auto& depth = q.mesh->rowW;
            const float near = depth[0]*cx + depth[1]*cy + depth[2]*cz + depth[3] - radius(depth);
            if (!(near > 0)) return 1;
            return view.height * std::max(radius(q.mesh->rowX), radius(q.mesh->rowY)) /
                   (near * std::min(w,h));
        }
        auto edge = [&](unsigned i) {
            float x = q.xy[i] - q.xy[0], y = q.xy[i+1] - q.xy[1];
            return std::sqrt(x*x + y*y);
        };
        return zoom * std::max(edge(2) / w, edge(6) / h);
    }

    bool plan(std::span<const Quad> quads, TextureView view, unsigned limit, const auto& images) {
        using namespace texture_levels;
        order_.clear();
        for (auto& [_, request] : requests_) request.active = false;
        const Asset<Texture>* previous{};
        Demand* last{};
        auto add = [&](const Asset<Texture>* asset, const Quad* quad) {
            if (!asset || !*asset || !asset->get()->mips) return true;
            if (asset != previous) {
                previous = asset;
                last = &requests_[asset->handle()];
            }
            auto& request = *last;
            if (!request.active) {
                const auto& image = **asset;
                const auto& chain = *image.mips;
                if (!image.width || !image.height || image.width > maxSide || image.height > maxSide ||
                    !valid(chain.encoding) || chain.levels != levels(image.width, image.height) ||
                    chain.bytes.size() != offset(chain.encoding, image.width, image.height, chain.levels))
                    return false;
                auto encoding = native(chain.encoding);
                request = {asset->handle(), image.width, image.height, chain.levels, 0,
                           offset(encoding, image.width, image.height, chain.levels), encoding, 0, true};
                order_.push_back(&request);
            }
            if (request.scale < 1)
                request.scale = quad ? std::max(request.scale, projected(*quad, view, request)) : 1.f;
            return true;
        };
        for (const auto& quad : quads) {
            if (!add(quad.texture, &quad)) return false;
            if (quad.shader) for (auto* extra : quad.shader->textures)
                if (!add(extra, nullptr)) return false;
        }
        std::erase_if(requests_, [](const auto& pair) { return !pair.second.active; });
        for (auto* request : order_) {
            auto& r = *request;
            const auto entry = images.find(r.handle);
            const auto* previousImage = entry == images.end() ? nullptr : entry->second.get();
            // Downgrade only with 20% headroom, avoiding oscillations near a boundary.
            for (float scale = r.scale; r.first + 1 < r.count; scale *= 2) {
                const float threshold = previousImage && previousImage->firstMip <= r.first ? .4f : .5f;
                if (extent(std::max(r.width,r.height), r.first) <= limit && scale > threshold) break;
                r.reduce();
            }
            resident += r.length;
        }
        // Select the largest saving first. Break ties by stable revision so
        // changing draw order never causes two large images to trade places.
        auto less = [](const Demand* a, const Demand* b) {
            const auto saving = [](const Demand* r) { return r->first + 1 < r->count ? r->front() : 0u; };
            const unsigned x = saving(a), y = saving(b);
            return x != y ? x < y : a->handle < b->handle;
        };
        if (resident > budget) {
            std::make_heap(order_.begin(), order_.end(), less);
            while (resident > budget && !order_.empty() && order_.front()->first + 1 < order_.front()->count) {
                std::pop_heap(order_.begin(), order_.end(), less);
                auto& r = *order_.back();
                resident -= r.front();
                r.reduce();
                std::push_heap(order_.begin(), order_.end(), less);
            }
        }
        // New large images start with a small preview. Let one oversized
        // promotion proceed per frame so every stable working set converges.
        constexpr unsigned burst = 8u << 20;
        for (auto* request : order_) {
            auto& r = *request;
            const auto entry = images.find(r.handle);
            const auto* old = entry == images.end() ? nullptr : entry->second.get();
            if (old && old->firstMip == r.first) continue;
            const unsigned target = r.length;
            if (!old || (uploaded && old->firstMip > r.first)) {
                while (r.first+1 < r.count && (!old || r.first < old->firstMip) &&
                       uploaded + r.length > burst) r.reduce();
            }
            resident -= target - r.length;
            if (!old || old->firstMip != r.first) uploaded += r.length;
        }
        for (const auto* request : order_) reduced += request->first != 0;
        return true;
    }
};

}
