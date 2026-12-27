#pragma once

#include <Alpha/Engine/CameraProjection2D.hpp>
#include <Alpha/Engine/Display2D.hpp>
#include <Alpha/Engine/GameFrame.hpp>

namespace Alpha::Engine::detail {
template<class Provider>
class GpuSightFog2D {
    static constexpr unsigned capacity = 64;
    Material surface_;
    const Provider* provider_{};
    std::uint64_t revision_{};
    bool ready_{};

    bool select(const Provider& provider) {
        const auto revision = provider.spriteShaderRevision();
        if (&provider == provider_ && revision == revision_) return ready_;
        provider_ = &provider;
        revision_ = revision;
        surface_.blend = "alpha";
        surface_.clearParameters();
        ready_ = surface_.setVec4("fogView", 0, 0, 0, 0) && surface_.setVec4("fogSettings", 0, 0, 0, 0);
        for (unsigned i = 1; ready_ && i <= capacity; ++i)
            ready_ = surface_.setRow("fogBounds", i, 0, 0, 0, 0) && surface_.setRow("fogOpacity", i, 0, 0);
        ready_ = ready_ && provider.validateSpriteShader(surface_);
        return ready_;
    }

  public:
    void shader(std::string_view name) {
        if (surface_.shader == name) return;
        surface_.shader = name;
        provider_ = nullptr;
    }
    bool prepare(const Provider& provider, const CameraProjection2D& camera, Point2D eye,
                 float opacity, float softness, const auto& bounds) {
        if (surface_.shader.empty() || bounds.size() > capacity || !select(provider)) return false;
        const auto centre = camera.centre - eye;
        if (!surface_.setVec4("fogView", centre.x, centre.y, camera.halfWidth, -camera.halfHeight) ||
            !surface_.setVec4("fogSettings", opacity, softness, float(bounds.size()), 0)) return false;
        unsigned row = 0;
        for (const auto& box : bounds) {
            ++row;
            if (!surface_.setRow("fogBounds", row, box.low.x, box.low.y, box.high.x, box.high.y) ||
                !surface_.setRow("fogOpacity", row, box.opacity, box.falloffDistance)) return false;
        }
        return true;
    }
    bool draw(GameFrame& frame, UI::WidgetArea area) const {
        static constexpr std::uint8_t white[]{255, 255, 255, 255};
        auto page = frame.bind({nullptr, 1, 1, 1, white});
        return page && frame.submitScreenQuad({short(area.x), short(area.y)},
            {short(area.x + area.w), short(area.y + area.h)}, 0xffffff, {0, 0, 1, 1},
            {*page, frame.style(Material(surface_))});
    }
};
}
