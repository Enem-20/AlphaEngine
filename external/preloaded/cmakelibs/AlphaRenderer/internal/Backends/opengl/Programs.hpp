#pragma once

#include "ProgramBuilder.hpp"
#include "ProgramCache.hpp"
#include "ProgramReflection.hpp"

namespace Alpha::Engine::Render::GL {

struct LinkedProgram {
    GLuint id{};
    UniformValues values;
};

class Programs {
    GLuint builtin_{}, lighting_{};
    UniformUploader uploader_;
    ProgramCache<LinkedProgram> cache_;
    std::vector<LinkedProgram*> bindings_;

    Result<LinkedProgram> link(const Profile& profile, const ShaderProgram& shader) const {
        auto id = createProgram(profile, &shader);
        if (!id) return std::unexpected(std::move(id).error());
        Pending pending{*id, destroy};
        ProgramReflection reflection;
        if (auto status = reflection.read(*id, shader, uploader_); !status)
            return std::unexpected(std::move(status).error());
        uploader_.bindSamplers(use, *id, builtin_, reflection.samplers);
        return LinkedProgram{std::exchange(pending.id, 0u), std::move(reflection.values)};
    }

public:
    PFNGLUSEPROGRAMPROC use{};
    PFNGLDELETEPROGRAMPROC destroy{};

    GLuint lighting() const noexcept { return lighting_; }

    Status init(GLuint builtin, const Profile& profile) {
        builtin_ = builtin;
        if (auto status = load(use, "glUseProgram"); !status) return status;
        if (auto status = load(destroy, "glDeleteProgram"); !status) return status;
        if (profile.backend == GraphicsBackend::OpenGL33) {
            auto linked = createProgram(profile, nullptr, true);
            if (!linked) return std::unexpected(std::move(linked).error());
            lighting_ = *linked;
        }
        return uploader_.init();
    }

    Result<LinkedProgram*> resolve(const Host& host, const Profile& profile, const ShaderProgram& shader) {
        return cache_.resolve(shader,
            [&](const ShaderProgram& source) { return link(profile, source); },
            [&](const char* message) { if (host.log) host.log(host.context, message); });
    }

    Status bind(const Host& host, const Profile& profile, std::span<const ShaderProgram* const> programs) {
        bindings_.clear();
        bindings_.reserve(programs.size());
        for (const auto* shader : programs) {
            auto linked = resolve(host, profile, *shader);
            if (!linked) return std::unexpected(std::move(linked).error());
            bindings_.push_back(*linked);
        }
        return {};
    }

    LinkedProgram* binding(std::size_t slot) const { return bindings_[slot]; }

    void collect() { cache_.collect(destroy); }

    void clear(auto&& release) {
        bindings_.clear();
        cache_.clear(release);
        if (lighting_) release(std::exchange(lighting_, 0u));
    }

    void upload(LinkedProgram& linked, const ShaderDraw& draw) const {
        uploader_.upload(linked.values, draw.words);
    }
};

}
