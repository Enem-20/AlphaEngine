#pragma once

#include "TextureCache.hpp"
#include "GLApi.hpp"

namespace Alpha::Engine::Render::GL {

template<class Device>
struct TextureUpload {
    const Device& gl;

    void deleteTextures(GLsizei count, const GLuint* textures) const { gl.deleteTextures(count, textures); }

    Result<GLuint> upload(const Texture* pixels, MaterialFilter filter, GLuint reuse) const {
        constexpr std::uint8_t white[]{255, 255, 255, 255};
        const auto width = pixels ? pixels->width : 1u;
        const auto height = pixels ? pixels->height : 1u;
        if (!width || !height || width > static_cast<unsigned>(gl.maxTextureSize) ||
            height > static_cast<unsigned>(gl.maxTextureSize) ||
            (pixels && pixels->pixels.size() != std::uint64_t{width} * height * 4))
            return fail("Invalid or unsupported OpenGL material texture size");

        GLuint texture = reuse;
        if (!texture) gl.genTextures(1, &texture);
        gl.bindTexture(GL_TEXTURE_2D, texture);
        const auto* data = pixels ? pixels->pixels.data() : white;
        if (reuse) {
            gl.texSubImage2D(GL_TEXTURE_2D, 0, 0, 0, static_cast<GLsizei>(width), static_cast<GLsizei>(height),
                          GL_RGBA, GL_UNSIGNED_BYTE, data);
        } else {
            const GLint sampling = filter == MaterialFilter::Nearest ? GL_NEAREST : GL_LINEAR;
            gl.texParameter(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, sampling);
            gl.texParameter(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, sampling);
            gl.texParameter(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
            gl.texParameter(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
            gl.texImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, static_cast<GLsizei>(width), static_cast<GLsizei>(height),
                       0, GL_RGBA, GL_UNSIGNED_BYTE, data);
        }
        gl.bindTexture(GL_TEXTURE_2D, 0);
        if (auto status = gl.checkGL(); !status) {
            if (!reuse) gl.deleteTextures(1, &texture);
            return std::unexpected(std::move(status).error());
        }
        return texture;
    }
};

}
