#pragma once

#include "../SpriteBatch.hpp"
#include "GLApi.hpp"
#include <bit>

namespace Alpha::Engine::Render::GL {

class SpriteStream {
    PFNGLBINDVERTEXARRAYPROC bindArray_{};
    PFNGLBUFFERSUBDATAPROC update_{};
    PFNGLDRAWARRAYSINSTANCEDPROC draw_{};
    PFNGLDRAWARRAYSINSTANCEDBASEINSTANCEPROC drawBase_{};
    GLuint vao_{}, buffer_{};
    std::size_t capacity_{}, next_{}, first_{};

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
    void init(const auto& gl, int major, int minor) {
        if (gl.profile.backend != GraphicsBackend::OpenGL33) return;
        PFNGLGENVERTEXARRAYSPROC generate{};
        PFNGLVERTEXATTRIBDIVISORPROC divisor{};
        if (!load(generate, "glGenVertexArrays") || !load(bindArray_, "glBindVertexArray") ||
            !load(divisor, "glVertexAttribDivisor") || !load(update_, "glBufferSubData") ||
            !load(draw_, "glDrawArraysInstanced")) return;
        if (major > 4 || (major == 4 && minor >= 2) || SDL_GL_ExtensionSupported("GL_ARB_base_instance"))
            drawBase_ = reinterpret_cast<PFNGLDRAWARRAYSINSTANCEDBASEINSTANCEPROC>(
                SDL_GL_GetProcAddress("glDrawArraysInstancedBaseInstance"));
        generate(1, &vao_);
        gl.generateBuffers(1, &buffer_);
        bindArray_(vao_);
        gl.bindBuffer(GL_ARRAY_BUFFER, buffer_);
        for (GLuint location : {0u, 1u, 3u, 8u}) {
            gl.enableAttribute(location);
            divisor(location, 1);
        }
        if (drawBase_) attributes(gl, 0);
        end(gl);
    }

    bool enabled() const { return buffer_ != 0; }

    void release(auto& gl) {
        if (buffer_) gl.deleteBuffers(1, &buffer_);
        buffer_ = 0;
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

    Status reserve(const auto& gl, std::size_t count) {
        if (count * 3 <= capacity_) return {};
        const auto capacity = 3 * std::bit_ceil(count);
        gl.bindBuffer(GL_ARRAY_BUFFER, buffer_);
        gl.bufferData(GL_ARRAY_BUFFER, capacity * sizeof(SpriteInstance), nullptr, GL_STREAM_DRAW);
        gl.bindBuffer(GL_ARRAY_BUFFER, gl.vertexBuffer);
        if (auto status = gl.checkGL(); !status) return status;
        capacity_ = capacity;
        next_ = 0;
        return {};
    }

    void upload(std::span<const SpriteInstance> items) {
        const auto count = items.size();
        first_ = next_ + count <= capacity_ ? next_ : 0;
        next_ = first_ + count;
        update_(GL_ARRAY_BUFFER, first_ * sizeof(SpriteInstance), items.size_bytes(), items.data());
    }

    void draw(const auto& gl, bool triangle, std::size_t offset, GLsizei count) const {
        const auto start = static_cast<GLuint>(first_ + offset);
        if (drawBase_) drawBase_(GL_TRIANGLES, triangle ? 6 : 0, triangle ? 3 : 6, count, start);
        else {
            attributes(gl, start);
            draw_(GL_TRIANGLES, triangle ? 6 : 0, triangle ? 3 : 6, count);
        }
    }
};

}
