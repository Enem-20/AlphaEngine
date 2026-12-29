#pragma once

#include "PostProcess.hpp"
#include "ScenePass.hpp"
#include "ShadowPass.hpp"

namespace Alpha::Engine::Render::GL {

class FrameRenderer {
    PostProcess post;
    GraphTargets targets;
    ShadowPass shadows;
    std::vector<GLuint> sceneTextures_;

    void drawGraph(auto& gl, const ScenePass& scene, const FrameStyle& style) {
        const auto& graph = *style.graph;
        constexpr Vertex fullscreen[]{
            {0,0,{},0,0}, {1,0,{},1,0}, {1,1,{},1,1}, {0,1,{},0,1}
        };
        constexpr std::array white{1.f, 1.f, 1.f, 1.f};
        bool quadReady = false;
        for (std::size_t i = 0; i < graph.nodes.size(); ++i) {
            const auto& node = graph.nodes[i];
            gl.timer.pass(node.kind == GraphKind::Fullscreen ? GpuPass::PostProcess : GpuPass::Geometry);
            targets.begin(gl, node, scene.width, scene.height);
            if (node.kind != GraphKind::Fullscreen) {
                quadReady = false;
                scene.clearTarget(gl, node.kind == GraphKind::Depth ? white : style.background);
                sceneTextures_.clear();
                if (node.selectiveTextures)
                    for (auto source : node.inputs) sceneTextures_.push_back(targets.input(graph, source));
                const auto albedo = node.inputs.empty() || node.selectiveTextures ? 0 : targets.input(graph, node.inputs[0]);
                scene.draw(gl, &node, albedo, 0, sceneTextures_);
            } else {
                const auto& bg = style.background;
                gl.clearColor(bg[0], bg[1], bg[2], bg[3]);
                gl.clear(GL_COLOR_BUFFER_BIT);
                if (!quadReady) {
                    gl.bufferData(GL_ARRAY_BUFFER, sizeof(fullscreen), fullscreen, GL_STREAM_DRAW);
                    gl.setBlend(MaterialBlend::Opaque);
                    quadReady = true;
                }
                const auto count = node.program ? node.inputs.size() : 1;
                for (std::size_t unit = 0; unit < count; ++unit) {
                    if (unit) gl.activeTexture(GL_TEXTURE0 + static_cast<GLuint>(unit));
                    gl.bindTexture(GL_TEXTURE_2D, targets.input(graph, node.inputs[unit]));
                }
                gl.programs.use(targets.shader(i));
                gl.vertexAttrib3f(2, 2.f, -2.f, node.slot == UINT32_MAX ? 1.f : -1.f);
                gl.disableAttribute(1);
                gl.vertexAttrib4fv(1, node.program ? node.params.data() : white.data());
                gl.drawElements(GL_TRIANGLES, 6, GL_UNSIGNED_SHORT, nullptr);
                gl.enableAttribute(1);
                gl.programs.use(gl.program);
                for (std::size_t unit = count; unit > 0; --unit) {
                    gl.bindTexture(GL_TEXTURE_2D, 0);
                    if (unit > 1) gl.activeTexture(GL_TEXTURE0 + static_cast<GLuint>(unit - 2));
                }
            }
            targets.resolve(gl, node);
        }
    }

public:
    std::uint64_t targetBytes() const noexcept { return targets.bytes() + post.bytes() + shadows.bytes(); }
    explicit FrameRenderer(const Framebuffers& fb) : post(fb) {}

    void retire(auto& pending) {
        post.retire(pending);
        targets.retire(pending);
        shadows.retire(pending);
    }

    void release(const auto& gl) {
        post.release(gl.deleteTextures);
        targets.release(gl);
        shadows.release(gl);
    }

    Status draw(auto& gl, const Host& host, std::span<const Quad> sorted, const DrawList& list,
                SpriteStaging& staging, const WindowView& view, int width, int height) {
        if (auto status = gl.programs.bind(host, gl.profile, list.programs()); !status) {
            gl.programs.collect();
            return status;
        }
        static const FrameStyle defaults;
        const auto& style = view.style ? *view.style : defaults;
        Status prepared;
        if (style.graph) {
            post.release(gl.deleteTextures);
            prepared = targets.prepare(gl, host, *style.graph, width, height);
        } else {
            targets.release(gl);
            prepared = post.prepare(gl, host, style.effects, width, height);
        }
        gl.programs.collect();
        if (!prepared) return prepared;
        if (auto status = shadows.draw(gl, list); !status) return status;
        const auto ranges = list.ranges();
        const auto overlay = OverlayRange::select(ranges, view.id, [&](const DrawRange& range) {
            return sorted[range.end - 1].overlayWindow;
        });
        const ScenePass scene{sorted, ranges.first(overlay.sceneEnd), list.samplers(), staging, width, height,
                              gl.instances.enabled() ? &gl.instances : nullptr, shadows.bindings()};
        if (style.graph) drawGraph(gl, scene, style);
        else {
            gl.timer.pass(GpuPass::Geometry);
            gl.viewport(0, 0, width, height);
            scene.clearTarget(gl, style.background);
            scene.draw(gl);
            if (!style.effects.empty()) {
                gl.timer.pass(GpuPass::PostProcess);
                post.draw(gl, style.effects);
            }
        }
        if (overlay.first != overlay.end) {
            const auto first = overlay.first ? ranges[overlay.first - 1].end : 0;
            auto ui = scene;
            ui.ranges = ranges.subspan(overlay.first, overlay.end - overlay.first);
            ui.draw(gl, nullptr, 0, first);
        }
        return gl.checkGL();
    }
};

}
