#pragma once

#include "GraphTargets.hpp"
#include "SpritePass.hpp"

namespace Alpha::Engine::Render::GL {

class PostProcess {
    const Framebuffers& fb;
    std::array<GLuint, 2> textures{}, framebuffers{};
    std::vector<GLuint> shaders;
    int width{}, height{};
    GLsizei count{};

    Status resize(const auto& gl, int w, int h, GLsizei images) {
        if (w == width && h == height && images == count) return {};
        if (w > gl.maxTextureSize || h > gl.maxTextureSize)
            return fail("OpenGL post-processing exceeds the maximum texture size");
        release(gl.deleteTextures);
        width = w;
        height = h;
        count = images;
        gl.genTextures(count, textures.data());
        if (fb.blit) fb.generate(count, framebuffers.data());
        bool complete = true;
        for (int i = 0; i < count; ++i) {
            gl.bindTexture(GL_TEXTURE_2D, textures[i]);
            gl.texImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, width, height, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
            gl.texParameter(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
            gl.texParameter(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
            gl.texParameter(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
            gl.texParameter(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
            if (fb.blit) {
                fb.bind(GL_FRAMEBUFFER, framebuffers[i]);
                fb.attach(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, textures[i], 0);
                complete = fb.check(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
                if (!complete) break;
            }
        }
        if (fb.blit) fb.bind(GL_FRAMEBUFFER, fb.screen);
        gl.bindTexture(GL_TEXTURE_2D, 0);
        auto status = gl.checkGL();
        if (!status || !complete) {
            release(gl.deleteTextures);
            if (!status) return status;
            return fail("Incomplete OpenGL post-processing framebuffer");
        }
        return {};
    }

public:
    std::uint64_t bytes() const noexcept { return std::uint64_t(width) * height * count * 4; }
    explicit PostProcess(const Framebuffers& f) : fb(f) {}
    void retire(auto& pending) {
        if (count) pending.deleteTextures(std::exchange(count, 0), textures.data());
    }

    void release(PFNGLDELETETEXTURESPROC deleteTextures) {
        if (!count) return;
        if (fb.blit) fb.destroy(count, framebuffers.data());
        deleteTextures(count, textures.data());
        count = 0;
    }

    Status prepare(auto& gl, const Host& host, std::span<const PostEffect> effects, int w, int h) {
        shaders.clear();
        if (effects.empty()) {
            release(gl.deleteTextures);
            return {};
        }
        if (auto s = gl.framebuffers.init(gl.profile); !s) return s;
        for (const auto& effect : effects) {
            if (!effect.program || effect.program->wordCount || effect.program->samplerCount)
                return fail("OpenGL post-processing expects only albedo and tint");
            auto linked = gl.programs.resolve(host, gl.profile, *effect.program);
            if (!linked) return std::unexpected(std::move(linked).error());
            shaders.push_back((*linked)->id);
        }
        return resize(gl, w, h, fb.blit && effects.size() > 1 ? 2 : 1);
    }

    void draw(auto& gl, std::span<const PostEffect> effects) const {
        constexpr Vertex quads[]{
            {0,0,{},0,0}, {1,0,{},1,0}, {1,1,{},1,1}, {0,1,{},0,1},
            {0,0,{},0,1}, {1,0,{},1,1}, {1,1,{},1,0}, {0,1,{},0,0}
        };
        gl.bufferData(GL_ARRAY_BUFFER, sizeof(quads), quads, GL_STREAM_DRAW);
        gl.vertexAttrib3f(2, 2.f, -2.f, 0.f);
        gl.disableAttribute(1);
        gl.setBlend(MaterialBlend::Opaque);
        if (fb.blit) {
            fb.bind(GL_DRAW_FRAMEBUFFER, framebuffers[0]);
            fb.blit(0, 0, width, height, 0, height, width, 0, GL_COLOR_BUFFER_BIT, GL_NEAREST);
        } else {
            gl.bindTexture(GL_TEXTURE_2D, textures[0]);
            fb.copy(GL_TEXTURE_2D, 0, 0, 0, 0, 0, width, height);
            constexpr float white[]{1,1,1,1};
            gl.vertexAttrib4fv(1, white);
            gl.drawElements(GL_TRIANGLES, 6, GL_UNSIGNED_SHORT, nullptr);
        }
        for (std::size_t i = 0; i < effects.size(); ++i) {
            const bool last = i + 1 == effects.size();
            if (fb.blit) {
                fb.bind(GL_FRAMEBUFFER, last ? fb.screen : framebuffers[(i + 1) % 2]);
                gl.bindTexture(GL_TEXTURE_2D, textures[i % 2]);
            } else {
                fb.copy(GL_TEXTURE_2D, 0, 0, 0, 0, 0, width, height);
            }
            gl.clear(GL_COLOR_BUFFER_BIT);
            gl.programs.use(shaders[i]);
            gl.vertexAttrib4fv(1, effects[i].params.data());
            gl.drawElements(GL_TRIANGLES, 6, GL_UNSIGNED_SHORT,
                            last ? nullptr : reinterpret_cast<void*>(6 * sizeof(GLushort)));
        }
        gl.bindTexture(GL_TEXTURE_2D, 0);
        gl.enableAttribute(1);
        gl.programs.use(gl.program);
    }
};

}
