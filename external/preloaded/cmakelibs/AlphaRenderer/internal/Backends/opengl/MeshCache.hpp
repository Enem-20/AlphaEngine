#pragma once

#include "DrawList.hpp"
#include "GLApi.hpp"
#include <limits>
#include <map>

namespace Alpha::Engine::Render::GL {

class MeshCache {
    struct Stream { GLuint id; bool used; std::uint64_t bytes; };
    std::map<std::uint64_t, Geometry> geometry_;
    std::map<std::uint64_t, Stream> streams_;

    static Result<Geometry> upload(const auto& gl, const Model& data) {
        if (data.vertices.empty() || data.indices.empty() || data.indices.size() % 3 ||
            data.indices.size() > std::size_t(std::numeric_limits<GLsizei>::max()) ||
            data.vertices.size() > std::size_t(std::numeric_limits<GLsizeiptr>::max()) / sizeof(ModelVertex) ||
            data.indices.size() > std::size_t(std::numeric_limits<GLsizeiptr>::max()) / sizeof(std::uint32_t) ||
            std::ranges::any_of(data.indices, [&](auto index) { return index >= data.vertices.size(); }))
            return fail("Invalid OpenGL model geometry");
        Geometry result{};
        result.bytes = data.vertices.size_bytes() + data.indices.size_bytes();
        result.indexCount = static_cast<GLsizei>(data.indices.size());
        gl.generateBuffers(2, result.buffers.data());
        gl.bindBuffer(GL_ARRAY_BUFFER, result.buffers[0]);
        gl.bufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(data.vertices.size_bytes()),
                   data.vertices.data(), GL_STATIC_DRAW);
        gl.bindBuffer(GL_ELEMENT_ARRAY_BUFFER, result.buffers[1]);
        gl.bufferData(GL_ELEMENT_ARRAY_BUFFER, static_cast<GLsizeiptr>(data.indices.size_bytes()),
                   data.indices.data(), GL_STATIC_DRAW);
        gl.bindBuffer(GL_ARRAY_BUFFER, gl.vertexBuffer);
        gl.bindBuffer(GL_ELEMENT_ARRAY_BUFFER, gl.indexBuffer);
        if (auto status = gl.checkGL(); !status) {
            gl.deleteBuffers(2, result.buffers.data());
            return std::unexpected(std::move(status).error());
        }
        return result;
    }

public:
    Result<GLuint> resolveStream(const auto& gl, const VertexStream& stream, ShaderLimits limits, bool& uploaded) {
        if (!stream.version || stream.widths.size() + 9 > limits.vertexAttributes ||
            stream.data.size() > std::size_t(std::numeric_limits<GLsizeiptr>::max()) / sizeof(float))
            return fail("Invalid OpenGL vertex stream");
        auto [entry, inserted] = streams_.try_emplace(stream.version);
        auto& vbo = entry->second;
        if (inserted) {
            vbo.bytes = stream.data.size() * sizeof(float);
            gl.generateBuffers(1, &vbo.id);
            gl.bindBuffer(GL_ARRAY_BUFFER, vbo.id);
            gl.bufferData(GL_ARRAY_BUFFER, stream.data.size() * sizeof(float), stream.data.data(), GL_STATIC_DRAW);
            gl.bindBuffer(GL_ARRAY_BUFFER, gl.vertexBuffer);
            if (auto status = gl.checkGL(); !status) {
                gl.deleteBuffers(1, &vbo.id);
                streams_.erase(entry);
                return std::unexpected(std::move(status).error());
            }
            uploaded = true;
        }
        vbo.used = true;
        return vbo.id;
    }

    std::uint64_t bytes() const noexcept {
        std::uint64_t result{};
        for (const auto& [_, mesh] : geometry_) result += mesh.bytes;
        for (const auto& [_, stream] : streams_) result += stream.bytes;
        return result;
    }

    struct Binding {
        const Geometry* mesh{};
        GLuint attributes{};
    };

    Result<const Geometry*> resolve(const auto& gl, const Asset<Model>& model, bool& uploaded) {
        if (!model || !model.version()) return fail("Invalid OpenGL mesh draw");
        auto found = geometry_.find(model.version());
        if (found == geometry_.end()) {
            auto value = upload(gl, *model);
            if (!value) return std::unexpected(std::move(value).error());
            found = geometry_.emplace(model.version(), *value).first;
            uploaded = true;
        }
        found->second.used = true;
        return &found->second;
    }

    Result<Binding> resolve(const auto& gl, const MeshDraw& draw, ShaderLimits limits, bool& uploaded) {
        if (!draw.model) return fail("Invalid OpenGL mesh draw");
        auto geometry = resolve(gl, *draw.model, uploaded);
        if (!geometry) return std::unexpected(std::move(geometry).error());
        Binding result{*geometry};
        if (draw.stream) {
            auto id = resolveStream(gl, *draw.stream, limits, uploaded);
            if (!id) return std::unexpected(std::move(id).error());
            result.attributes = *id;
        }
        return result;
    }

    void collect(const auto& gl, bool all = false) {
        for (auto it = geometry_.begin(); it != geometry_.end();) {
            if (!all && std::exchange(it->second.used, false)) ++it;
            else {
                gl.deleteBuffers(2, it->second.buffers.data());
                it = geometry_.erase(it);
            }
        }
        for (auto it = streams_.begin(); it != streams_.end();) {
            if (!all && std::exchange(it->second.used, false)) ++it;
            else {
                gl.deleteBuffers(1, &it->second.id);
                it = streams_.erase(it);
            }
        }
    }
};

}
