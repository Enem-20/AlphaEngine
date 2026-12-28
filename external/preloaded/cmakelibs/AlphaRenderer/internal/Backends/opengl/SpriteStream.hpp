#pragma once

#include "SpritePacking.hpp"
#include "GLApi.hpp"

namespace Alpha::Engine::Render::GL {

class SpriteStream {
    PFNGLBINDVERTEXARRAYPROC bindArray_{};
    PFNGLDRAWARRAYSINSTANCEDPROC draw_{};
    GLuint vao_{}, buffer_{};
    std::uint64_t uploaded_{};

    static void attributes(const auto& gl, std::size_t first) {
        auto set = [&](GLuint location, std::size_t offset) {
            gl.pointer(location, 4, GL_FLOAT, GL_FALSE, sizeof(SpriteInstance),
                       reinterpret_cast<const void*>(first * sizeof(SpriteInstance) + offset));
        };
        set(0, offsetof(SpriteInstance, xy));
        set(1, offsetof(SpriteInstance, color));
        set(3, offsetof(SpriteInstance, xy) + sizeof(float) * 4);
        set(8, offsetof(SpriteInstance, uv));
    }

public:
    void init(const auto& gl) {
        if (gl.profile.backend != GraphicsBackend::OpenGL33) return;
        PFNGLGENVERTEXARRAYSPROC generate{};
        PFNGLVERTEXATTRIBDIVISORPROC divisor{};
        if (!load(generate, "glGenVertexArrays") || !load(bindArray_, "glBindVertexArray") ||
            !load(divisor, "glVertexAttribDivisor") || !load(draw_, "glDrawArraysInstanced")) return;
        generate(1, &vao_);
        gl.generateBuffers(1, &buffer_);
        bindArray_(vao_);
        gl.bindBuffer(GL_ARRAY_BUFFER, buffer_);
        for (GLuint location : {0u, 1u, 3u, 8u}) {
            gl.enableAttribute(location);
            divisor(location, 1);
        }
        end(gl);
    }

    bool enabled() const { return buffer_ != 0; }
    void invalidate() { uploaded_ = 0; }

    void release(auto& gl) {
        if (buffer_) gl.deleteBuffers(1, &buffer_);
        buffer_ = 0;
        invalidate();
    }

    void begin(const auto& gl, int width, int height, float flip) const {
        bindArray_(vao_);
        gl.bindBuffer(GL_ARRAY_BUFFER, buffer_);
        const GLfloat projection[]{2.f / width, -2.f / height, flip, 0.f};
        gl.vertexAttrib4fv(2, projection);
    }

    void end(const auto& gl) const {
        bindArray_(gl.vao);
        gl.bindBuffer(GL_ARRAY_BUFFER, gl.vertexBuffer);
    }

    void upload(const auto& gl, SpritePacking::Batch batch) {
        if (batch.revision == uploaded_) return;
        // Replace the entire store. Previously submitted draws can keep their old
        // storage, and every range is relative to this batch, even on GL 3.3.
        gl.bufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(batch.instances.size_bytes()),
                      batch.instances.data(), GL_STREAM_DRAW);
        uploaded_ = batch.revision;
    }

    void draw(const auto& gl, bool triangle, std::size_t offset, GLsizei count) const {
        attributes(gl, offset);
        draw_(GL_TRIANGLES, triangle ? 6 : 0, triangle ? 3 : 6, count);
    }
};

}
