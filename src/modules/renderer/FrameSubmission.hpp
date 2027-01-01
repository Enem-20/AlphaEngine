#pragma once

#include "MeshBatch.hpp"

#include "GraphicsPlan.hpp"
#include "Materials.hpp"
#include "SpriteBatch.hpp"
#include "TextureIndexing.hpp"
#include <Alpha/Engine/FrameCapture.hpp>
#include <map>
#include <unordered_map>

namespace Alpha::Engine::Render {

class FrameSubmission {
    struct Range {
        std::size_t first, end, stage;
    };
    using Style = std::shared_ptr<const FrameStyle>;
    std::shared_ptr<Snapshot> frozen_;
    std::weak_ptr<const FrameCapture::Snapshot> session_;
    std::vector<Range> ranges_;
    Style style_, preview_;
    std::size_t previewStage_{SIZE_MAX};

    struct Recorder {
        using Kind = FrameCapture::Kind;
        FrameCapture::Snapshot frame;
        const Snapshot& scene;
        std::span<const ScenePass> passes;
        std::vector<Range>& ranges;
        std::unordered_map<const Asset<Texture>*, std::string> names;
        std::vector<std::uint32_t> slots;
        std::vector<std::size_t> listed;

        void images(const Materials& materials) {
            for (std::size_t i = 0; i < scene.textures.size(); ++i)
                if (scene.textures[i]) names.emplace(&scene.textures[i], materials.textureName(i));
            for (std::size_t i = 0; i < scene.frameAtlases.size(); ++i)
                if (scene.frameAtlases[i]) names.emplace(scene.frameAtlases[i].get(), "Atlas " + std::to_string(i));
            for (const auto& packet : scene.shaders)
                if (packet) for (const auto& [path, texture] : packet->images) names.emplace(&texture, path);
        }

        FrameCapture::Image image(const Asset<Texture>* asset) const {
            if (!asset || !*asset) return {"White"};
            auto it = names.find(asset);
            return {it == names.end() || it->second.empty() ? "Texture" : it->second,
                    asset->handle().value(), (*asset)->width, (*asset)->height};
        }
        static std::string input(const RenderGraph& graph, const GraphNode& node, std::size_t i) {
            auto link = node.link(i);
            const auto& source = graph.nodes[link.node];
            return link.output ? source.extra[link.output - 1].target : source.target;
        }
        static TextureHandle handle(const Asset<Texture>* asset) { return asset ? asset->handle() : TextureHandle{}; }
        // Reconstruct the device-local slots only for an explicit capture.
        // Overflow and custom shaders keep their ordinary batch boundaries.
        void indexImages(const FrameStyle* style, unsigned capacity) {
            if (!capacity || TextureIndexing::overridesAlbedo(style) || !TextureIndexing::mixed(scene.sorted)) return;
            std::map<std::pair<TextureHandle, MaterialFilter>, std::uint32_t> images;
            slots.resize(scene.sorted.size(), UINT32_MAX);
            for (std::size_t i = 0; i < slots.size(); ++i) {
                const auto& q = scene.sorted[i];
                if (!TextureIndexing::eligible(q)) continue;
                const auto key = std::pair{handle(q.texture), q.filter};
                if (images.size() < capacity)
                    slots[i] = images.try_emplace(key, static_cast<std::uint32_t>(images.size())).first->second;
                else if (auto it = images.find(key); it != images.end()) slots[i] = it->second;
            }
            listed.resize(images.size());
        }
        bool indexed(std::size_t i) const { return !slots.empty() && slots[i] != UINT32_MAX; }
        bool same(std::size_t first, std::size_t next) const {
            const auto& a = scene.sorted[first];
            const auto& b = scene.sorted[next];
            if (indexed(first) != indexed(next)) return false;
            if (indexed(first))
                return a.mesh ? compatibleMeshInstances(a, b) : compatibleSprites(a, b, true, true);
            if (a.mesh)
                return (frame.backend == GraphicsBackend::Vulkan || frame.backend == GraphicsBackend::OpenGL33) &&
                       compatibleMeshes(a, b, handle(a.texture), handle(b.texture));
            auto shader = [&](const ShaderDraw& first, const ShaderDraw& second) {
                return frame.backend != GraphicsBackend::Vulkan && first.program->version == second.program->version &&
                       std::ranges::equal(first.words, second.words) &&
                       std::ranges::equal(first.textures, second.textures, {}, handle, handle);
            };
            return a.filter == b.filter && compatibleSprites(a, b, handle(a.texture), handle(b.texture), shader);
        }
        void geometry(std::size_t first, std::size_t last, std::size_t stage, const RenderGraph* graph = nullptr) {
            const auto* node = graph ? &graph->nodes[stage] : nullptr;
            std::size_t endBatch{};
            while (first < last) {
                const auto& q = scene.sorted[first];
                if (first >= endBatch && !q.mesh)
                    endBatch = frame.backend == GraphicsBackend::Vulkan ? last : first + spriteBatchSize;
                auto end = first + 1;
                while (end < last && (q.mesh || end < endBatch) && same(first, end)) ++end;
                auto& draw = frame.draws.emplace_back();
                draw.kind = q.mesh ? Kind::Mesh : q.triangle ? Kind::Triangles : Kind::Sprites;
                draw.pass = node ? node->name : q.overlayWindow ? "Overlay" : "Scene";
                if (q.pass < passes.size()) {
                    auto& layer = passes[q.pass].layer;
                    if (!layer.empty()) draw.pass += " / " + layer;
                    else if (passes.size() > 1) draw.pass += " " + std::to_string(q.pass);
                }
                draw.target = node ? node->target : "screen";
                draw.instances = end - first;
                draw.triangles = draw.instances * (q.mesh ? (*q.mesh->model)->indices.size() / 3 : q.triangle ? 1 : 2);
                draw.blend = q.blend;
                draw.filter = q.filter;
                draw.state = q.state;
                draw.shader = q.shader ? q.shader->program->path : q.mesh ? "Built-in mesh" : "Built-in sprite";
                const auto slot = node && node->selectiveTextures ? q.renderTexture : 0;
                if (node && slot < node->inputs.size()) draw.textures.push_back({input(*graph, *node, slot)});
                else if (indexed(first)) {
                    for (auto i = first; i < end; ++i) {
                        auto& stamp = listed[slots[i]];
                        if (stamp == frame.draws.size()) continue;
                        stamp = frame.draws.size();
                        auto& binding = draw.textures.emplace_back(image(scene.sorted[i].texture));
                        binding.slot = slots[i];
                        binding.filter = scene.sorted[i].filter;
                    }
                } else draw.textures.push_back(image(q.texture));
                if (q.shader) {
                    auto textures=q.shader->textures;
                    if (const auto* atlas=q.shader->shadows) {
                        draw.textures.push_back({"depthAtlas",atlas->id,
                                                 atlas->side*atlas->columns,atlas->side*atlas->rows});
                        textures=textures.subspan(1);
                    }
                    for (auto* texture:textures) draw.textures.push_back(image(texture));
                }
                ranges.push_back({first, end, stage});
                first = end;
            }
        }
        void record(const FrameStyle* style) {
            const auto& items = scene.sorted;
            auto lower = [&](std::uint32_t pass) {
                return std::size_t(std::ranges::lower_bound(items, pass, {}, &Quad::pass) - items.begin());
            };
            const auto overlay = lower(UINT32_MAX);
            if (style && style->graph) {
                frame.graph = true;
                const auto& graph = *style->graph;
                for (std::size_t i = 0; i < graph.nodes.size(); ++i) {
                    const auto& node = graph.nodes[i];
                    if (node.kind == GraphKind::Scene || node.kind == GraphKind::Depth) {
                        geometry(lower(node.firstPass), lower(node.firstPass + node.passCount), i, &graph);
                        continue;
                    }
                    auto& draw = frame.draws.emplace_back();
                    draw.kind = node.kind == GraphKind::Compute ? Kind::Compute : Kind::Fullscreen;
                    draw.pass = node.name;
                    draw.target = node.target;
                    draw.shader = node.program ? node.program->path : "Built-in copy";
                    for (std::size_t j = 0; j < node.inputs.size(); ++j)
                        draw.textures.push_back({input(graph, node, j)});
                    ranges.push_back({0, 0, i});
                }
            } else {
                geometry(0, overlay, 0);
                if (style) for (std::size_t i = 0; i < style->effects.size(); ++i) {
                    const auto& effect = style->effects[i];
                    auto& draw = frame.draws.emplace_back();
                    draw.kind = Kind::Fullscreen;
                    draw.pass = effect.name.empty() ? "Post " + std::to_string(i + 1) : effect.name;
                    draw.target = i + 1 == style->effects.size() ? "screen" : "Post " + std::to_string(i + 1);
                    draw.shader = effect.program ? effect.program->path : "Built-in copy";
                    draw.textures.push_back({i ? "Post " + std::to_string(i) : "Scene"});
                    ranges.push_back({0, 0, i + 1});
                }
            }
            geometry(overlay, items.size(), SIZE_MAX);
        }
    };

    Style preview(std::size_t count) {
        if (!style_ || count == ranges_.size()) return style_;
        const auto stage = count ? ranges_[count - 1].stage : SIZE_MAX - 1;
        if (stage == SIZE_MAX) return style_;
        if (stage == previewStage_) return preview_;
        auto result = std::make_shared<FrameStyle>();
        result->background = style_->background;
        if (count && style_->graph) {
            const auto& nodes = style_->graph->nodes;
            if (stage + 1 >= nodes.size()) return style_;
            auto graph = std::make_shared<RenderGraph>();
            graph->nodes.assign(nodes.begin(), nodes.begin() + stage + 1);
            for (const auto& node : graph->nodes)
                for (std::size_t i = 0; i <= node.extra.size(); ++i)
                    graph->slots = std::max(graph->slots, node.outputSlot(i) + 1);
            auto& screen = graph->nodes.emplace_back();
            screen.kind = GraphKind::Fullscreen;
            screen.target = screen.name = "screen";
            screen.level = nodes[stage].level + 1;
            for (std::uint32_t i = 0; i <= nodes[stage].extra.size(); ++i) {
                if (nodes[stage].bufferOutput(i)) continue;
                screen.connect({static_cast<std::uint32_t>(stage), i});
                break;
            }
            if (screen.inputs.empty()) return style_;
            result->graph = std::move(graph);
        } else if (count) result->effects.assign(style_->effects.begin(), style_->effects.begin() + stage);
        previewStage_ = stage;
        return preview_ = std::move(result);
    }

    static void retainOverlay(Snapshot& scene, std::size_t overlays) {
        auto& last = scene.shards.back().quads;
        for (auto& shard : scene.shards)
            if (&shard.quads != &last) shard.quads.clear();
        last.erase(last.begin(), last.end() - overlays);
    }

public:
    void submit(FrameCapture& capture, Snapshot& scene, Style& style, std::size_t overlays,
                std::span<const ScenePass> passes, GraphicsBackend backend, const Materials& materials,
                unsigned indexedCapacity) {
        if (capture.pending()) {
            frozen_ = std::make_shared<Snapshot>(scene.shards.size());
            std::swap(scene, *frozen_);
            auto& source = frozen_->shards.back().quads;
            scene.shards.back().quads.assign(source.end() - overlays, source.end());
            source.resize(source.size() - overlays);
            frozen_->collect();
            style_ = style;
            Recorder recorder{{backend}, *frozen_, passes, ranges_};
            recorder.images(materials);
            recorder.indexImages(style.get(), indexedCapacity);
            recorder.record(style.get());
            session_ = capture.publish(std::move(recorder.frame));
        } else if (auto session = session_.lock(); session && session.get() == capture.snapshot()) {
            retainOverlay(scene, overlays);
        } else {
            capture.clear();
            return;
        }
        auto& quads = scene.shards.back().quads;
        for (std::size_t i = 0; i < overlays; ++i) quads[i].id = UINT64_MAX - overlays + i;
        scene.recording = frozen_;
        const auto& source = frozen_->sorted;
        for (std::size_t i = 0; i < capture.visible(); ++i) {
            const auto& range = ranges_[i];
            quads.insert(quads.end(), source.begin() + range.first, source.begin() + range.end);
        }
        style = preview(capture.visible());
    }
};
}
