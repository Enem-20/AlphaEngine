#pragma once

#include "RenderTypes.hpp"
#include "SceneUniforms.hpp"
#include <Alpha/Engine/Drawable.hpp>
#include <map>
#include <string>
#include <tuple>

namespace Alpha::Engine::Render {

struct MaterialServices {
    ResourceAccess resources;
    JobService jobs;
    std::span<const OverlayQuad> overlay;

    MaterialServices(const Host& host) noexcept : resources(host), jobs(host.jobs),
        overlay(host.overlay ? host.overlay(host.context) : std::span<const OverlayQuad>{}) {}
};

class Materials {
    struct Key {
        MaterialRef source;
        TextureRef texture;
        ShaderRef shader;
        std::vector<std::string> components;
        std::vector<MaterialVariant> variants;
    };
    struct Less {
        using is_transparent = void;
        static auto view(const Key& m) {
            return std::tie(m.source.path, m.texture.path, m.shader.path, m.components, m.variants);
        }
        static auto view(const Material& m) {
            return std::tie(m.sourceRef().path, m.textureRef().path, m.shaderRef().path, m.components, m.variants);
        }
        bool operator()(const auto& a, const auto& b) const { return view(a) < view(b); }
    };
    struct Use {
        std::size_t index;
        bool inheritBlend, inheritFilter, inheritState;
        ComponentReader reader;
        const VertexAttributes* attributes;
        std::span<const MaterialParameter> parameters;
    };
    using Bin = std::map<Key, std::vector<Use>, Less>;
    struct Binding {
        Asset<Material> base;
        Asset<Texture> texture;
        ShaderPlan plan;
        std::shared_ptr<ShaderPacket> previous;
        std::shared_ptr<ShaderPacket> spare;
        SceneUniforms scene{nullptr};
        std::string diagnostic;
        std::uint64_t checked{};
        ShaderLimits capabilities{};
        std::optional<RasterState> selectedState;
        std::size_t slot = SIZE_MAX;

        void commit(const std::shared_ptr<ShaderPacket>&);
        Status refresh(const ResourceAccess&, const Key&, bool vulkan, ShaderLimits, std::span<const Bin>, Snapshot&,
                       std::shared_ptr<ShaderPacket>& packet);
    };
    using Cache = std::map<Key, Binding, Less>;

    std::vector<Bin> bins_;
    Cache cache_;
    std::vector<Cache::value_type*> active_;
    struct OverlayRun { std::size_t first, end, slot; };
    std::vector<OverlayRun> overlayRuns_;

    std::size_t activate(const Key&);
    bool parallelPreparation(std::size_t uses, std::size_t count, const ResourceAccess&) const;
    Status appendOverlay(Snapshot&, std::span<const OverlayQuad>);
public:
    explicit Materials(std::size_t workers) : bins_(workers) {}
    void repeatView(std::size_t worker, std::size_t offset) {
        for (auto& [_, uses] : bins_[worker]) {
            const auto n = uses.size();
            uses.reserve(n * 2);
            for (std::size_t i = 0; i < n; ++i) {
                auto next = uses[i];
                next.index += offset;
                uses.push_back(next);
            }
        }
    }
    std::string_view textureName(std::size_t slot) const {
        if (slot >= active_.size()) return {};
        const auto& [key, binding] = *active_[slot];
        if (!key.texture.path.empty()) return key.texture.path;
        if (binding.base) return binding.base->textureRef().path;
        return {};
    }
    Status apply(std::size_t worker, std::size_t index, Quad&, const Material&, ComponentReader = {}, const VertexAttributes* = nullptr);
    Status resolve(const MaterialServices&, Snapshot&, bool vulkan = false, ShaderLimits limits = {},
                   const SceneProjections* views = nullptr, std::span<const ScenePass> passes = {});
};

}
