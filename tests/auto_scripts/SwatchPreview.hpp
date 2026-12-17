#pragma once

#include "../TestAsset.hpp"
#include <Alpha/Engine/Script.hpp>
#include <optional>

namespace game {

class SwatchPreview {
    std::optional<Alpha::Engine::AssetWatch<Swatch>> color_;

public:
    Alpha::Engine::Status Start(Alpha::Engine::ScriptContext& ctx) {
        auto result = ctx.resources().watch<Swatch>(std::string(ctx.argument()));
        if (!result) return std::unexpected(result.error());
        color_ = std::move(*result);
        return {};
    }

    void Update(Alpha::Engine::ScriptContext& ctx, float) {
        if (!color_) return;
        const auto& channels = color_->current()->rgba;
        ctx.transform().position = {float(channels[0]), float(channels[1]), float(channels[2])};
    }
};

}
