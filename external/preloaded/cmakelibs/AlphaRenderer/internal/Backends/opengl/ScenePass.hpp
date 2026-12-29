#pragma once

#include "DrawList.hpp"
#include "SpritePass.hpp"
#include "../GpuTimeline.hpp"

namespace Alpha::Engine::Render::GL {

struct ScenePass {
    std::span<const Quad> sorted;
    std::span<const DrawRange> ranges;
    std::span<const GLuint> samplers;
    SpriteStaging& staging;
    int width, height;
    SpriteStream* instances;
    std::span<const GLuint> shadowAtlases;

    void clearTarget(const auto& gl, const std::array<float, 4>& bg) const {
        gl.clearColor(bg[0], bg[1], bg[2], bg[3]);
        gl.clear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT | (gl.limits.stencil ? GL_STENCIL_BUFFER_BIT : 0));
    }

    void draw(auto& gl, const GraphNode* node = nullptr, GLuint input = 0, std::size_t start = 0,
              std::span<const GLuint> textures = {}) const {
        if (ranges.empty()) return;
        auto selected = ranges;
        float targetWidth = width, targetHeight = height;
        if (node) {
            auto lower = [&](std::uint64_t pass) {
                return std::ranges::lower_bound(ranges, pass, {}, [&](const DrawRange& range) {
                    return sorted[range.end - 1].pass;
                });
            };
            const auto begin = lower(node->firstPass);
            const auto end = lower(std::uint64_t{node->firstPass} + node->passCount);
            if (begin == end) return;
            if (begin != ranges.begin()) start = (begin - 1)->end;
            selected = {begin, end};
            const auto extent = node->extent.size(width, height);
            targetWidth = static_cast<float>(extent[0]);
            targetHeight = static_cast<float>(extent[1]);
        }
        const float flip = node ? -1.f : 1.f;
        GLuint activeUnit{}, highestUnit{}, activeProgram = gl.program;
        auto bind = [&](GLuint unit, GLuint texture) {
            if (gl.bound[unit] == texture) return;
            if (activeUnit != unit) {
                gl.activeTexture(GL_TEXTURE0 + unit);
                activeUnit = unit;
            }
            gl.bindTexture(GL_TEXTURE_2D, texture);
            gl.bound[unit] = texture;
        };
        auto material = [&](const DrawRange& range) {
            const auto index = sorted[range.end - 1].renderTexture;
            bind(0, index < textures.size() ? textures[index] : input ? input : range.albedo);
            auto* linked = range.shader ? gl.programs.binding(range.program) : nullptr;
            const auto& quad = sorted[range.end - 1];
            const bool lit = gl.programs.lighting() && instanceMesh(quad) && quad.mesh->irradiance;
            const auto next = linked ? linked->id : lit ? gl.programs.lighting() : gl.program;
            if (activeProgram != next) {
                gl.programs.use(next);
                activeProgram = next;
            }
            if (linked) {
                const auto count = static_cast<GLuint>(range.shader->textures.size());
                highestUnit = std::max(highestUnit, count);
                for (GLuint i = 0; i < count; ++i)
                    bind(i + 1, !i && range.shader->shadows ? shadowAtlases[range.shadowSlot]
                                                            : samplers[range.firstSampler + i]);
                gl.programs.upload(*linked, *range.shader);
            }
            gl.setBlend(range.blend);
        };
        constexpr RasterState defaults{.depth = Compare::Off, .depthWrite = 1};
        RasterState active = defaults;
        GLuint extraBuffer{};
        std::size_t extraCount{};
        auto extras = [&](GLuint buffer, const VertexStream* stream) {
            if (extraBuffer == buffer) return;
            extraBuffer = buffer;
            const auto count = stream ? stream->widths.size() : 0;
            gl.bindBuffer(GL_ARRAY_BUFFER, gl.vertexBuffer);
            for (std::size_t j = count; j < extraCount; ++j) {
                gl.disableAttribute(9 + j);
                gl.pointer(9 + j, 1, GL_FLOAT, GL_FALSE, sizeof(Vertex), nullptr);
            }
            if (stream) {
                gl.bindBuffer(GL_ARRAY_BUFFER, buffer);
                std::size_t offset{};
                for (std::size_t j = 0; j < count; ++j) {
                    if (j >= extraCount) gl.enableAttribute(9 + j);
                    gl.pointer(9 + j, stream->widths[j], GL_FLOAT, GL_FALSE, stream->stride * sizeof(float),
                            reinterpret_cast<void*>(offset));
                    offset += stream->widths[j] * sizeof(float);
                }
            }
            extraCount = count;
        };
        const Geometry* current{};
        SpritePass sprites(staging, instances, sorted.first(selected.back().end));
        std::size_t first = start;
        for (const auto& range : selected) {
            const auto& item = sorted[first];
            if (gl.timer.active()) gl.timer.pass(drawPass(item));
            auto state = item.state;
            if (state.depth == Compare::Auto) state.depth = item.world() ? Compare::LessEqual : Compare::Off;
            if (state.depthWrite < 0)
                state.depthWrite = item.world() && range.blend == MaterialBlend::Opaque && state.depth != Compare::Off;
            if (state.depth == Compare::Off && state.depthWrite) state.depth = Compare::Always;
            if (active != state) {
                gl.raster(active, state, node != nullptr);
                active = state;
            }
            if (range.mesh && !current) sprites.end(gl);
            extras(range.attributes, item.mesh ? item.mesh->stream : nullptr);
            material(range);
            if (range.mesh) {
                if (!current) {
                    gl.disableAttribute(1);
                    gl.enableAttribute(4);
                    gl.vertexAttrib3f(2, 0, 0, flip);
                }
                if (current != range.mesh) {
                    current = range.mesh;
                    gl.bindMesh(*current);
                }
                const auto run = sorted.subspan(first, range.end - first);
                if (!gl.meshInstances.draw(gl, run, current->indexCount, targetWidth, targetHeight)) {
                    for (const auto& quad : run) {
                        const auto values = quad.world() ? meshConstants(quad, targetWidth, targetHeight)
                                                         : meshConstants(quad, width, height);
                        gl.vertexAttrib4fv(1, values.color.data());
                        gl.vertexAttrib4fv(5, values.rowX.data());
                        gl.vertexAttrib4fv(6, values.rowY.data());
                        gl.vertexAttrib4fv(7, values.rowW.data());
                        gl.vertexAttrib4fv(8, values.uv.data());
                        if (activeProgram == gl.programs.lighting() && quad.mesh->irradiance) {
                            gl.vertexAttrib4fv(9, quad.mesh->irradiance->data());
                            gl.vertexAttrib4fv(10, quad.mesh->irradiance->data()+4);
                        }
                        gl.drawElements(GL_TRIANGLES, current->indexCount, GL_UNSIGNED_INT, nullptr);
                    }
                }
                first = range.end;
                continue;
            }
            if (first == start || current) {
                if (current) gl.bindQuads();
                current = nullptr;
                sprites.begin(gl, width, height, flip);
            }
            sprites.draw(gl, first, range.end);
            first = range.end;
        }
        if (current) gl.bindQuads();
        else sprites.end(gl);
        extras(0, nullptr);
        if (active != defaults) gl.raster(active, defaults, node != nullptr);
        if (activeProgram != gl.program) gl.programs.use(gl.program);
        for (GLuint unit = 0; unit <= highestUnit; ++unit) bind(unit, 0);
        if (activeUnit) gl.activeTexture(GL_TEXTURE0);
    }
};

}
