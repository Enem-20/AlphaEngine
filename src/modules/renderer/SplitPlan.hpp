#pragma once

#include "GraphicsPlan.hpp"
#include <Alpha/Contracts/RenderFrame.hpp>

namespace Alpha::Engine::Render {
// One scene gather, two independent projections. Reuse the render graph's
// target and texture infrastructure for clipping, MSAA and final composition.
class SplitPlan {
    using Views = RenderFrame::SplitViews;
    using Style = std::shared_ptr<const FrameStyle>;
    using Size = std::array<unsigned, 2>;
    Style source_, result_;
    std::array<Size, 2> sizes_{};
    std::vector<ScenePass> passes_;

    static Style compose(const FrameStyle& base, std::array<Size, 2> sizes, unsigned stride) {
        auto graph = std::make_shared<RenderGraph>();
        auto& nodes = graph->nodes;
        GraphNode combine{.name = "Split screen", .target = "Combined", .firstPass = 2 * stride,
                          .passCount = 1, .selectiveTextures = true};
        for (unsigned i = 0; i < 2; ++i) {
            const auto prefix = "View " + std::to_string(i + 1) + " / ";
            const auto& size = sizes[i];
            const auto first = unsigned(nodes.size());
            if (base.graph) {
                graph->hdr = base.graph->hdr;
                const auto offset = graph->slots;
                graph->slots += base.graph->slots;
                for (const auto& original : base.graph->nodes) {
                    auto& node = nodes.emplace_back(original);
                    node.name = prefix + original.name;
                    node.target = prefix + original.target;
                    node.firstPass += stride * i;
                    node.extent = {original.extent.size(size[0], size[1])};
                    for (auto& index : node.inputs) index += first;
                    for (auto& output : node.extra) {
                        output.target = prefix + output.target;
                        output.slot += offset;
                    }
                    node.slot = original.slot == UINT32_MAX ? graph->slots++ : original.slot + offset;
                }
            } else {
                nodes.push_back({.name = prefix + "Scene", .target = prefix + "Scene",
                                 .slot = graph->slots++, .extent = {size},
                                 .firstPass = stride * i, .passCount = stride});
                for (const auto& effect : base.effects)
                    nodes.push_back({.kind = GraphKind::Fullscreen, .name = prefix + effect.name,
                                     .target = prefix + effect.name, .slot = graph->slots++,
                                     .inputs = {unsigned(nodes.size() - 1)}, .program = effect.program,
                                     .params = effect.params, .extent = {size}});
            }
            combine.connect({unsigned(nodes.size() - 1)});
        }
        combine.slot = graph->slots++;
        nodes.push_back(std::move(combine));
        nodes.push_back({.kind = GraphKind::Fullscreen, .name = "Present", .target = "screen",
                         .inputs = {unsigned(nodes.size() - 1)}});
        auto result = std::make_shared<FrameStyle>();
        result->background = base.background;
        result->graph = std::move(graph);
        return result;
    }

public:
    static const Views* select(const RenderFrame* frame, const Snapshot& scene) {
        // GameFrame retains every view descriptor. The usual path needs no
        // search through the packed scene and allocates no render targets.
        if (!frame || frame->retained.empty()) return nullptr;
        const auto* views = frame->splitScreen();
        if (!views) return nullptr;
        for (const auto& shard : scene.shards) if (!shard.quads.empty()) return views;
        // A sprite-only scene can still have a native canvas. Default and
        // window draws have already been clipped or belong to the global UI.
        if (frame->commands) for (unsigned i = 0; i < frame->count; ++i) {
            const auto layer = frame->commands[i].layer;
            if (layer == DrawCommand::Layer::Canvas || layer == DrawCommand::Layer::Projected) return views;
        }
        return nullptr;
    }

    std::span<const ScenePass> begin(const Views& views, Style& style, std::span<const ScenePass> passes,
                                     Snapshot& scene, auto& meshes, auto& materials) {
        const auto stride = unsigned(passes.size());
        const std::array sizes{Size{views.views[0].width, views.views[0].height},
                               Size{views.views[1].width, views.views[1].height}};
        if (!result_ || source_ != style || sizes != sizes_ || passes_.size() != 2 * stride) {
            static const FrameStyle defaults;
            source_ = style;
            sizes_ = sizes;
            result_ = compose(style ? *style : defaults, sizes, stride);
            passes_.assign(passes.begin(), passes.end());
            passes_.insert(passes_.end(), passes.begin(), passes.end());
        }
        style = result_;
        for (unsigned i = 0; i < 2; ++i) {
            // Pass-specific lenses and render textures keep their own camera.
            const auto id = views.views[i].camera;
            const auto* camera = id ? meshes.camera(id) : nullptr;
            for (unsigned j = 0; j < stride; ++j) {
                if (passes[j].camera || passes[j].channel) continue;
                auto& output = passes_[i * stride + j];
                output.mask = passes[j].mask;
                if (camera) {
                    output.camera = GraphCamera{camera->transform.position, camera->transform.rotation,
                                                 camera->settings.verticalFov};
                    output.mask &= camera->view.mask;
                } else output.camera.reset();
            }
        }
        // Copy only worker-local draw records. Geometry, materials and
        // textures still refer to a single source and a single asset cache.
        for (std::size_t worker = 0; worker < scene.shards.size(); ++worker) {
            auto& items = scene.shards[worker].quads;
            const auto count = items.size();
            if (!count) continue;
            items.reserve(count * 2);
            for (std::size_t i = 0; i < count; ++i) {
                auto next = items[i];
                next.pass += stride;
                items.push_back(next);
            }
            meshes.repeatView(worker, count);
            materials.repeatView(worker, count);
        }
        return passes_;
    }

    // Sprite coordinates are normalized by the backend against the whole
    // drawable. Fit the authored canvas into each smaller target first.
    void present(const Views& views, Snapshot& scene, const Host& host) const {
        float width = float(host.width), height = float(host.height);
        Camera2D camera;
        if (auto window = host.windows().main()) {
            camera = window->camera().value_or(Camera2D{});
            if (auto p = window->pointer(); p && p->drawableWidth > 0 && p->drawableHeight > 0) {
                width = float(p->drawableWidth);
                height = float(p->drawableHeight);
            }
        }
        struct Fit { float x, y, sx, sy; };
        Fit fit[2];
        for (unsigned i = 0; i < 2; ++i) {
            const auto& v = views.views[i];
            const auto scale = std::min(float(v.width) / views.canvasWidth, float(v.height) / views.canvasHeight);
            const auto sx = width * scale / (v.width * camera.zoom), sy = height * scale / (v.height * camera.zoom);
            fit[i] = {camera.x + (width / camera.zoom - sx * views.canvasWidth) * .5f,
                      camera.y + (height / camera.zoom - sy * views.canvasHeight) * .5f, sx, sy};
        }
        const auto count = unsigned(passes_.size());
        for (auto& shard : scene.shards) for (auto& q : shard.quads) {
            if (q.world() || q.pass >= count || q.overlayWindow) continue;
            const auto& f = fit[q.pass >= count / 2];
            if (auto* mesh = q.mesh) {
                for (auto& x : mesh->rowX) x *= f.sx;
                for (auto& y : mesh->rowY) y *= f.sy;
                mesh->rowX[3] += f.x;
                mesh->rowY[3] += f.y;
            } else {
                for (unsigned j = 0; j < q.xy.size(); j += 2) {
                    q.xy[j] = q.xy[j] * f.sx + f.x;
                    q.xy[j + 1] = q.xy[j + 1] * f.sy + f.y;
                }
            }
        }
        for (unsigned i = 0; i < 2; ++i) {
            const auto& v = views.views[i];
            const float x = camera.x + v.x / camera.zoom, y = camera.y + v.y / camera.zoom;
            const float right = x + v.width / camera.zoom, bottom = y + v.height / camera.zoom;
            scene.shards.front().quads.push_back(Quad{.id = i, .xy = {x,y, right,y, right,bottom, x,bottom},
                .color = {1,1,1,1}, .blend = MaterialBlend::Opaque, .pass = count, .renderTexture = i});
        }
    }
};
}
