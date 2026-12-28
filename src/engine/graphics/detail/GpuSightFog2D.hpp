#pragma once

#include <Alpha/Engine/CameraProjection2D.hpp>
#include <Alpha/Engine/Display2D.hpp>
#include <Alpha/Engine/GameFrame.hpp>
#include <Alpha/Engine/detail/SightFogSectors.hpp>

namespace Alpha::Engine::detail {
template<class Provider>
class GpuSightFog2D {
    static constexpr unsigned capacity = SightFogSectors::capacity;
    Material surface_;
    const Provider* provider_{};
    std::uint64_t revision_{};
    bool ready_{};
    bool uploaded_{};
    unsigned rows_{};
    bool indexed_{};

    bool select(const Provider& provider) {
        const auto revision = provider.spriteShaderRevision();
        if (&provider == provider_ && revision == revision_) return ready_;
        provider_ = &provider;
        revision_ = revision;
        uploaded_ = false;
        surface_.blend = "alpha";
        surface_.clearParameters();
        ready_ = surface_.setVec4("fogView", 0, 0, 0, 0) && surface_.setVec4("fogSettings", 0, 0, 0, 0);
        for (unsigned i = 1; ready_ && i <= capacity; ++i)
            ready_ = surface_.setRow("fogBounds", i, 0, 0, 0, 0) && surface_.setRow("fogOpacity", i, 0, 0);
        ready_ = ready_ && provider.validateSpriteShader(surface_);
        return ready_;
    }

    bool upload(const auto& bounds) {
        SightFogSectors sectors;
        indexed_ = sectors.partition(bounds);
        rows_ = indexed_ ? sectors.count : unsigned(bounds.size());
        for (unsigned i = 0; i < rows_; ++i) {
            const auto& box = bounds[indexed_ ? sectors.indices[i] : i];
            if (!surface_.setRow("fogBounds", i + 1, box.low.x, box.low.y, box.high.x, box.high.y) ||
                !surface_.setRow("fogOpacity", i + 1, box.opacity, box.falloffDistance)) return false;
        }
        if (indexed_) {
            for (unsigned i = 0; i < sectors.ranges.size(); ++i) {
                const auto [start, diagonal, end] = sectors.ranges[i];
                if (!surface_.setRow("fogBounds", rows_ + i + 1, start, diagonal, end, 0)) return false;
            }
        }
        return true;
    }

  public:
    void shader(std::string_view name) {
        if (surface_.shader == name) return;
        surface_.shader = name;
        provider_ = nullptr;
    }
    bool prepare(const Provider& provider, const CameraProjection2D& camera, Point2D eye,
                 float opacity, float softness, const auto& bounds, bool changed = true) {
        if (surface_.shader.empty() || bounds.size() > capacity || !select(provider)) return false;
        if (changed || !uploaded_) {
            uploaded_ = upload(bounds);
            if (!uploaded_) return false;
        }
        const auto centre = camera.centre - eye;
        return surface_.setVec4("fogView", centre.x, centre.y, camera.halfWidth, -camera.halfHeight) &&
               surface_.setVec4("fogSettings", opacity, softness, float(rows_), indexed_ ? 1.f : 0.f);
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
