#pragma once

#include "RenderTypes.hpp"

namespace Alpha::Engine::Render {

struct ScenePass {
    enum class Space { All, World, Screen };
    Space space = Space::All;
    std::string layer;
    Material material;
    bool depth{}, active = true;
    std::optional<GraphCamera> camera;
    std::optional<unsigned> channel;
    unsigned mask = ~0u;
    std::vector<std::string> textures;

    bool bind(Quad& quad, const RenderTexture* texture) const noexcept {
        if (!(quad.visibility & mask)) return false;
        if (!texture || texture->target.empty()) return true;
        const auto match = std::ranges::find(textures, texture->target);
        if (match == textures.end()) return false;
        quad.renderTexture = static_cast<std::uint32_t>(match - textures.begin());
        return true;
    }

    bool matches(std::string_view name, bool world) const noexcept {
        return active && (layer.empty() || name == layer) &&
            (space == Space::All || (space == Space::World) == world);
    }
};

struct GraphSource {
    GraphNode node;
    std::string shader;
    std::vector<std::string> inputs;
    std::map<std::string, std::string, std::less<>> named;
    bool enabled = true;
    std::vector<std::string> fallback;
};

Result<RenderGraph> compileGraph(std::span<const GraphSource>);
std::shared_ptr<const RenderGraph> filterGraph(const RenderGraph&, const GraphicsProfile&);

class GraphicsPlan {
    struct Effect {
        std::string name;
        std::string shader;
        std::array<float, 4> params{1, 1, 1, 1};
        ProgramPtr program;
        bool optional{};
        std::string diagnostic;
    };
    struct Definition {
        std::vector<ScenePass> passes{1};
        std::vector<Effect> effects;
        std::vector<GraphSource> graph;
        std::array<float, 4> background = FrameStyle{}.background;
    };
    static Result<Definition> parse(std::string_view);
    std::uint64_t checked_{};
    std::string source_;
    bool vulkan_{};
    ShaderLimits limits_;
    std::uint64_t seen_{};
    std::uint64_t active_{};
    Result<Definition> requested_{Definition{}};
    std::vector<ScenePass> passes_{1};
    std::vector<ProgramPtr> programs_;
    std::shared_ptr<const FrameStyle> style_;
    std::shared_ptr<const FrameStyle> unfiltered_;
    std::shared_ptr<const FrameStyle> customized_;
    std::vector<GraphicsProfile::Override> applied_;
    std::string diagnostic_;

    Status load(const ResourceAccess&, bool vulkan, ShaderLimits, const std::string&);
public:
    Status refresh(const ResourceAccess&, bool vulkan, ShaderLimits, const std::string& source = "graphics.json");
    std::span<const ScenePass> passes() const noexcept { return passes_; }
    std::uint32_t framePass() const noexcept {
        for (std::size_t i = 0; i < passes_.size(); ++i) {
            const auto& pass = passes_[i];
            if (!pass.layer.empty() && pass.matches("frame", false)) return static_cast<std::uint32_t>(i);
        }
        return UINT32_MAX;
    }
    const std::shared_ptr<const FrameStyle>& style(bool effects = true) const noexcept {
        return effects ? style_ : unfiltered_;
    }
    std::shared_ptr<const FrameStyle> style(const GraphicsProfile&);
};

}
