#pragma once

#include "../MeshBatch.hpp"
#include "GLApi.hpp"

namespace Alpha::Engine::Render::GL {

class MeshStream {
    PFNGLDRAWELEMENTSINSTANCEDPROC draw_{};
    PFNGLVERTEXATTRIBDIVISORPROC divisor_{};
    GLuint buffer_{};
    std::vector<MeshConstants> staging_;
public:
    void init(const auto& gl) {
        if (gl.profile.backend != GraphicsBackend::OpenGL33) return;
        if (!load(divisor_, "glVertexAttribDivisor") || !load(draw_, "glDrawElementsInstanced"))
            draw_ = nullptr;
    }

    void release(auto& gl) {
        if (buffer_) gl.deleteBuffers(1, &buffer_);
        buffer_ = 0;
    }

    bool draw(const auto& gl, std::span<const Quad> items, int indices, float width, float height) {
        if (!draw_ || items.size() < 2) return false;
        if (!buffer_) gl.generateBuffers(1, &buffer_);
        if (!buffer_) return false;
        gl.bindBuffer(GL_ARRAY_BUFFER, buffer_);
        static constexpr GLuint attributes[]{5, 6, 7, 1, 8};
        static_assert(sizeof(MeshConstants) == sizeof(GLfloat) * 20);
        constexpr std::size_t capacity = 4096;
        staging_.reserve(std::min(items.size(), capacity));
        bool bound = false;
        while (!items.empty()) {
            const auto batch = items.first(std::min(items.size(), capacity));
            staging_.clear();
            for (const auto& item : batch) staging_.push_back(meshConstants(item, width, height));
            gl.bufferData(GL_ARRAY_BUFFER, staging_.size() * sizeof(MeshConstants), staging_.data(), GL_STREAM_DRAW);
            if (!bound) {
                std::size_t offset{};
                for (auto loc : attributes) {
                    gl.pointer(loc, 4, GL_FLOAT, GL_FALSE, sizeof(MeshConstants), reinterpret_cast<void*>(offset));
                    gl.enableAttribute(loc);
                    divisor_(loc, 1);
                    offset += 4 * sizeof(GLfloat);
                }
                bound = true;
            }
            draw_(GL_TRIANGLES, indices, GL_UNSIGNED_INT, nullptr, static_cast<GLsizei>(batch.size()));
            items = items.subspan(batch.size());
        }
        for (auto loc : attributes) {
            divisor_(loc, 0);
            gl.disableAttribute(loc);
        }
        gl.bindBuffer(GL_ARRAY_BUFFER, gl.vertexBuffer);
        return true;
    }
};

}
