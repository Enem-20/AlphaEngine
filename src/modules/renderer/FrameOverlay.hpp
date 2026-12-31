#pragma once

#include "Materials.hpp"
#include "GraphicsPlan.hpp"
#include <Alpha/Engine/Frame.hpp>
#include <Alpha/Engine/Camera3D.hpp>
#include <Alpha/Engine/UI.hpp>
#include <cstring>
#include <limits>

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
        std::shared_ptr<Atlas> current, spare;
        unsigned idle{}, spareIdle{};
        static constexpr unsigned releaseAfter = 60;

        void unused() {
            if (current && ++idle >= releaseAfter) *this = {};
        }
        std::shared_ptr<const Asset<Texture>> texture() const {
            return {current, &current->asset};
        }

        Status load(const OverlayServices& host, const TexturePage& page) {
            idle = 0;
            if (spare && ++spareIdle >= releaseAfter) spare.reset();
            if (source == page) return {};
            if (!host.nextResourceVersion) return fail("Missing frame texture version service");
            const auto version = host.nextResourceVersion(host.context) | (std::uint64_t{1} << 63);
            if (source.width != page.width || source.height != page.height) {
                current.reset();
                spare.reset();
            }
            if (current.use_count() > 1) {
                current.swap(spare);
                spareIdle = 0;
            }
            if (current.use_count() != 1) current = std::make_shared<Atlas>();
            const auto size = page.width * page.height * 4;
            if (page.rgba) current->rgba.assign(page.rgba, page.rgba + size);
            else {
                current->rgba.resize(size);
                page.copyRgba(current->rgba.data());
            }
            current->texture = {page.width, page.height, current->rgba};
            auto asset = Asset<Texture>::take({Texture::assetType, sizeof(Texture), alignof(Texture),
                                               &current->texture, version});
            if (!asset) return std::unexpected(std::move(asset).error());
            current->asset = std::move(*asset);
            source = page;
            return {};
        }
    };
    std::vector<Slot> slots_;

    template<class T>
    static const T* component(ComponentReader source) {
        if (!source.find) return nullptr;
        return static_cast<const T*>(source.find(source.context, T::type).instance);
    }

    static Status route(const DrawCommand& draw, std::span<const ScenePass> passes,
                        std::vector<Quad>& quads, auto&& emit) {
        const auto reader = draw.surface.components;
        const auto* layer = component<RenderLayer>(reader);
        if (layer && !layer->visible) return {};
        const auto name = layer ? std::string_view(layer->name) : std::string_view("default");
        const auto* mask = component<RenderMask>(reader);
        const auto* texture = component<RenderTexture>(reader);
        const auto z = draw.layer == DrawCommand::Layer::Projected ? std::numeric_limits<float>::lowest()
                                                                  : std::numeric_limits<float>::max();
        auto append = [&](unsigned slot, const ScenePass* pass) -> Status {
            auto& quad = quads.emplace_back();
            quad.z = z;
            quad.pass = slot;
            if (mask) quad.visibility = mask->bits;
            if (pass && !pass->bind(quad, texture)) {
                quads.pop_back();
                return {};
            }
            return emit(quad);
        };
        if (passes.empty()) return append(0, nullptr);
        for (unsigned i = 0; i < passes.size(); ++i) {
            if (!passes[i].matches(name, false)) continue;
            if (auto status = append(i, &passes[i]); !status) return status;
        }
        return {};
    }

public:
    [[nodiscard]] Status append(const OverlayServices& host, Snapshot& scene, Materials& materials,
                                std::uint32_t pass = UINT32_MAX, std::span<const ScenePass> passes = {}) {
        scene.frameAtlases.clear();
        if (!host.frame || !host.frame->count) {
            for (auto& slot : slots_) slot.unused();
            return {};
        }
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
            const auto* canvas = draw.layer == DrawCommand::Layer::Window
                ? component<UI::Canvas>(draw.surface.components) : nullptr;
            if (draw.layer == DrawCommand::Layer::Window) {
                if (!canvas || !canvas->window) return fail("Window draw requires a target canvas");
                if (!canvas->visible) continue;
            }
            const auto slot = draw.surface.page;
            const auto* page = draw.textured() ? frame.texture(slot) : nullptr;
            if (draw.textured()) {
                if (!page || !page->valid() || !draw.h || draw.u + draw.w > page->width ||
                    draw.v + draw.h > page->height)
                    return fail("Frame sprite outside texture page");
                auto& texture = scene.frameAtlases[slot];
                if (!texture) {
                    if (auto status = slots_[slot].load(host, *page); !status) return status;
                    texture = slots_[slot].texture();
                }
            }
            auto emit = [&](Quad& quad) -> Status {
                const auto id = quads.size() - 1;
                quad.id = id;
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
                return {};
            };
            if (draw.layer == DrawCommand::Layer::Default || canvas) {
                auto& quad = quads.emplace_back();
                quad.pass = canvas ? UINT32_MAX : pass;
                quad.overlayWindow = canvas ? canvas->window : target;
                if (auto status = emit(quad); !status) return status;
            } else if (auto status = route(draw, passes, quads, emit); !status) return status;
        }
        for (std::size_t i = 0; i < slots_.size(); ++i)
            if (!scene.frameAtlases[i]) slots_[i].unused();
        return {};
    }
};
}
