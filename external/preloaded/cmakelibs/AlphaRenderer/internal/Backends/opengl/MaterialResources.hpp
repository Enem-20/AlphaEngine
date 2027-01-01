#pragma once

#include "MeshCache.hpp"
#include "TextureUpload.hpp"
#include <Alpha/Contracts/GpuProfile.hpp>

namespace Alpha::Engine::Render::GL {

class MaterialResources {
    TextureCache images_;
    MeshCache meshes_;
    std::vector<TextureCache::Key> last_;
    std::vector<GLuint> selected_;

    Status casters(const auto& gl, DrawList& list, ShaderLimits limits, bool shared, bool& uploaded) {
        // Casters outside the camera frustum may have no visible mesh draw.
        for (const auto* plan : list.shadows()) {
            for (const auto& model : plan->models) {
                auto geometry = meshes_.resolve(gl, model, uploaded);
                if (!geometry) return std::unexpected(std::move(geometry).error());
                list.addCaster(*geometry);
            }
            for (const auto& mask : plan->masks) {
                auto image = images_.resolve(TextureUpload{gl}, {mask.texture.handle(), mask.filter},
                                             mask.texture.get(), shared, uploaded);
                if (!image) return std::unexpected(std::move(image).error());
                list.addMask(*image);
            }
            for (const auto& skin : plan->skins) {
                if (!skin.stream || skin.rows.size()>limits.vertexWords)
                    return fail("Invalid OpenGL shadow palette");
                auto buffer = meshes_.resolveStream(gl,*skin.stream,limits,uploaded);
                if (!buffer) return std::unexpected(std::move(buffer).error());
                list.addSkin(*buffer);
            }
        }
        return {};
    }

    Status bind(const auto& device, const Quad& quad, ShaderLimits limits, bool shared, bool& uploaded) {
        auto resolve = [&](std::size_t unit, const Asset<Texture>* asset) -> Status {
            if ((unit && !asset) || (asset && (!*asset || !asset->handle())))
                return fail("Invalid OpenGL material texture");
            const TextureCache::Key key{asset ? asset->handle() : TextureHandle{},
                                        asset ? quad.filter : MaterialFilter::Nearest};
            if (!selected_[unit] || key != last_[unit]) {
                auto image = images_.resolve(device, key, asset ? asset->get() : nullptr, shared, uploaded);
                if (!image) return std::unexpected(std::move(image).error());
                selected_[unit] = *image;
                last_[unit] = key;
            }
            return {};
        };
        if (auto status = resolve(0, quad.texture); !status) return status;
        const auto* shader = quad.shader;
        if (!shader) return {};
        if (!shader->program || shader->program->samplerCount != shader->textures.size() ||
            shader->program->wordCount != shader->words.size())
            return fail("Invalid OpenGL material bindings");
        if (shader->textures.size() > limits.samplers || shader->words.size() > limits.words)
            return fail("OpenGL fragment shader exceeds device limits: " + shader->program->path);
        for (std::size_t j = 0; j < shader->textures.size(); ++j)
            if (auto status = resolve(j + 1, shader->textures[j]); !status) return status;
        return {};
    }

public:
    GpuMemory memory() const noexcept {
        return {.textures = images_.activeBytes(), .cachedTextures = images_.cachedBytes(), .meshes = meshes_.bytes()};
    }

    Status prepare(const auto& gl, std::span<const Quad> sorted, ShaderLimits limits, bool shared, DrawList& list) {
        last_.resize(limits.samplers + 1);
        selected_.assign(last_.size(), 0);
        bool uploaded = false;
        const TextureUpload device{gl};
        Status status;
        for (std::size_t i = 0; i < sorted.size();) {
            const auto& quad = sorted[i];
            MeshCache::Binding binding;
            if (quad.mesh) {
                auto mesh = meshes_.resolve(gl, *quad.mesh, limits, uploaded);
                if (!mesh) {
                    status = std::unexpected(std::move(mesh).error());
                    break;
                }
                binding = *mesh;
            }
            status = bind(device, quad, limits, shared, uploaded);
            if (!status) break;
            i = list.append(sorted, i, selected_, binding.mesh, binding.attributes);
        }
        if (status) status = casters(gl, list, limits, shared, uploaded);
        images_.collect(gl);
        meshes_.collect(gl);
        if (uploaded && shared) gl.finish();
        if (!status) return status;
        return gl.checkGL();
    }

    Status idle(auto&& withContext) { return images_.idle(withContext); }

    void clear(const auto& gl) {
        images_.clear(gl);
        meshes_.collect(gl, true);
    }
};

}
