#pragma once

#include "Materials.hpp"
#include <Alpha/Engine/Frame.hpp>
#include <cstring>

namespace Alpha::Engine::Render {

struct OverlayServices {
    const RenderFrame* frame;
    Windows windows;
    void* context;
    decltype(Host::nextResourceVersion) nextResourceVersion;

    OverlayServices(const Host& host) noexcept
        : frame(host.frame), windows(host.windows()), context(host.context),
          nextResourceVersion(host.nextResourceVersion) {}
};

class FrameOverlay {
    struct Atlas {
        std::vector<std::uint8_t> rgba;
        Texture texture;
        Asset<Texture> asset;
    };

    struct Slot {
        TexturePage source{};
        std::shared_ptr<const Asset<Texture>> texture;

        Status load(const OverlayServices& host, const TexturePage& page) {
            if (source.pixels == page.pixels && source.rgba == page.rgba && source.revision == page.revision &&
                source.width == page.width && source.height == page.height) return {};
            if (!host.nextResourceVersion) return fail("Missing frame texture version service");
            const auto version = host.nextResourceVersion(host.context) | (std::uint64_t{1} << 63);
            auto data = std::make_shared<Atlas>();
            const auto size = page.width * page.height;
            data->rgba.resize(size * 4);
            if (page.rgba) std::memcpy(data->rgba.data(), page.rgba, size * 4);
            else for (unsigned i = 0; i < size; ++i)
                TexturePage::expand(page.pixels[i], data->rgba.data() + 4 * i);
            data->texture = {page.width, page.height, data->rgba};
            auto asset = Asset<Texture>::take({Texture::assetType, sizeof(Texture), alignof(Texture),
                                               &data->texture, version});
            if (!asset) return std::unexpected(std::move(asset).error());
            data->asset = std::move(*asset);
            texture = std::shared_ptr<const Asset<Texture>>(data, &data->asset);
            source = page;
            return {};
        }
    };
    std::vector<Slot> slots_;

public:
    [[nodiscard]] Status append(const OverlayServices& host, Snapshot& scene, Materials& materials,
                                std::uint32_t pass = UINT32_MAX) {
        scene.frameAtlases.clear();
        if (!host.frame || !host.frame->count) return {};
        const auto& frame = *host.frame;
        if (!frame.commands || scene.shards.empty() || (frame.pageCount && !frame.pages) || frame.pageCount > UINT16_MAX)
            return fail("Invalid render frame");
        WindowId target{};
        if (pass == UINT32_MAX || host.windows.count() != 1) {
            auto window = frame.window ? host.windows.get(frame.window) : host.windows.main();
            if (!window) return std::unexpected(std::move(window).error());
            pass = UINT32_MAX;
            target = window->id();
        }
        slots_.resize(std::size_t(frame.pageCount) + 1);
        scene.frameAtlases.resize(slots_.size());
        const auto worker = scene.shards.size() - 1;
        auto& quads = scene.shards[worker].quads;
        quads.reserve(quads.size() + frame.count);
        for (unsigned i = 0; i < frame.count; ++i) {
            const auto& draw = frame.commands[i];
            const auto slot = draw.surface.page;
            const auto* page = draw.textured() ? frame.texture(slot) : nullptr;
            if (draw.textured()) {
                if (!page || !page->valid() || !draw.h || draw.u + draw.w > page->width ||
                    draw.v + draw.h > page->height)
                    return fail("Frame sprite outside texture page");
                auto& texture = scene.frameAtlases[slot];
                if (!texture) {
                    if (auto status = slots_[slot].load(host, *page); !status) return status;
                    texture = slots_[slot].texture;
                }
            }
            const auto id = quads.size();
            auto& quad = quads.emplace_back();
            quad.id = id;
            quad.pass = pass;
            quad.overlayWindow = target;
            for (unsigned j = 0; j < 4; ++j) {
                quad.xy[j * 2] = draw.points[j].x;
                quad.xy[j * 2 + 1] = draw.points[j].y;
            }
            auto channel = [&](unsigned shift) { return ((draw.color >> shift) & 255) / 255.f; };
            quad.color = {channel(16), channel(8), channel(0), 1.f};
            if (page) {
                quad.filter = MaterialFilter::Nearest;
                quad.texture = scene.frameAtlases[slot].get();
                quad.uv = {float(draw.u) / page->width, float(draw.v) / page->height,
                           float(draw.w) / page->width, float(draw.h) / page->height};
            }
            if (draw.mapping.mapped) {
                quad.triangle = true;
                for (unsigned j = 0; j < 3; ++j) {
                    const auto& t = draw.mapping.corners[j];
                    auto local = [](unsigned value, unsigned start, unsigned size) {
                        const unsigned offset = std::clamp(value, start, start + size) - start;
                        return static_cast<std::uint8_t>((offset * 255 + size / 2) / size);
                    };
                    quad.coordinates[2*j] = page ? local(t.u, draw.u, draw.w) : t.u;
                    quad.coordinates[2*j+1] = page ? local(t.v, draw.v, draw.h) : t.v;
                }
            }
            if (const auto* material = draw.surface.material) {
                auto status = materials.apply(worker, id, quad, *material, draw.surface.components);
                if (!status) return status;
                if (page && material->filter.empty()) quad.filter = MaterialFilter::Nearest;
            }
        }
        return {};
    }
};
}
