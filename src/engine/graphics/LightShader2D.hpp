#pragma once

#include <Alpha/Engine/Game.hpp>
#include <string_view>
#if !ALPHA_PS1
#include <string>
#endif

namespace Alpha::Engine {
class LightShader2D {
#if !ALPHA_PS1
    std::string shader_;
    unsigned preset_{};
    std::uint64_t revision_{};

  public:
    void select(const Runtime& runtime, bool enabled, unsigned preset, auto path) {
        if (!enabled) {
            shader_.clear();
            return;
        }
        const auto revision = runtime.assetRevision();
        if (!shader_.empty() && preset == preset_ && revision == revision_) return;
        shader_.clear();
        revision_ = revision;
        preset_ = preset;
        const auto material = runtime.resources().load<Material>(path(preset));
        if (material) shader_ = (*material)->shader;
    }
    std::string_view name() const { return shader_; }
#else
  public:
    void select(const Runtime&, bool, unsigned, auto) {}
    std::string_view name() const { return {}; }
#endif
};
}
