#pragma once

#include <Alpha/Engine/CameraProjection2D.hpp>
#include <Alpha/Engine/LightSettings2D.hpp>
#include <Alpha/Engine/SpriteBatch2D.hpp>
#include <optional>
#if !ALPHA_PS1
#include <Alpha/Engine/detail/SightFog2D.hpp>
#include <Alpha/Engine/detail/SpriteShadowCache2D.hpp>
#endif

namespace Alpha::Engine {
struct SightMask2D {
    std::optional<Occluder2D> bounds;
    float opacity{1}, falloff{};
};

struct SpriteSurface2D {
    bool casts{};
    std::optional<Occluder2D> fallback, footprint;
};

class SpriteLighting2D {
    using Image = SpriteBatch2D::Image;
    using Area = UI::WidgetArea;
#if !ALPHA_PS1
    detail::SightFog2D fog_;
    detail::SpriteShadowCache2D shadows_;
    unsigned revision_{};
    bool fogEnabled_{};

    static unsigned shade(unsigned color, float darkness) {
        return detail::modulate(color, unsigned((1 - darkness) * 255 + .5f) * 0x010101);
    }

  public:
    static constexpr bool tracksOcclusion = true;
    struct Surface {
        SpriteSurface2D geometry;
        bool background{};
        void refresh(bool dirty, bool isBackground, auto describe) {
            if (dirty) geometry = describe();
            background = isBackground;
        }
        bool behindFog() const { return background; }
    };

    void clear() {
        ++revision_;
        fog_.clear();
    }
    unsigned revision() const { return revision_; }
    void configure(float opacity, float softness, std::string_view shader = "shaders/sight-fog.slang") {
        fog_.configure(opacity, softness, shader);
    }
    void aim(Point2D eye) { fog_.aim(eye); }
    bool bind(auto& field, Point2D position, const Occluder2D* obstacle, bool casts, auto describe) {
        const auto [sprite, mask] = describe();
        const bool partial = mask.bounds && mask.opacity < 1;
        if (obstacle && !field.obstacle(position + obstacle->centre, obstacle->half, casts && !sprite, !partial))
            return false;
        if (mask.bounds) fog_.add(position + mask.bounds->centre, mask.bounds->half, mask.opacity, mask.falloff);
        return true;
    }
    unsigned tint(Point2D point, unsigned color) const { return shade(color, fog_.darkness(point)); }
    bool begin(SpriteBatch2D& batch, Area area, const CameraProjection2D& camera, auto background) {
        shadows_.begin();
        fogEnabled_ = fog_.enabled();
        return !fogEnabled_ || (background() && fog_.draw(batch.frame(), area, camera, batch.shaderRuntime()));
    }
    bool draw(const Surface& surface, const Image& image, Point2D centre, Point2D size, unsigned color, auto emit) {
        const auto& geometry = surface.geometry;
        if (geometry.casts) shadows_.add(image.source, centre, size, 0, false, geometry.fallback);
        if (!fogEnabled_) return emit(color);
        if (surface.background) return true;
        const Point2D foot = centre - Point2D{0, size.y * .5f};
        const auto& box = geometry.footprint;
        const float darkness = box ? fog_.darkness(foot, {centre + box->centre, box->half}) : fog_.darkness(foot);
        return emit(shade(color, darkness));
    }
    void finish(const Runtime& runtime, auto& field, auto actors) {
        actors([&](const Image& image, Point2D centre, Point2D size, unsigned frame, bool mirrored) {
            shadows_.add(image.source, centre, size, frame, mirrored);
        });
        shadows_.update(runtime.resources(), runtime.assetRevision(), field);
    }
#else
  public:
    static constexpr bool tracksOcclusion = false;
    struct Surface {
        void refresh(bool, bool, auto) {}
        bool behindFog() const { return false; }
    };

    void clear() {}
    unsigned revision() const { return 0; }
    void configure(float, float) {}
    void aim(Point2D) {}
    bool bind(auto& field, Point2D position, const Occluder2D* obstacle, bool casts, auto) {
        return !obstacle || field.obstacle(position + obstacle->centre, obstacle->half, casts);
    }
    unsigned tint(Point2D, unsigned color) const { return color; }
    bool begin(SpriteBatch2D&, Area, const CameraProjection2D&, auto) { return true; }
    bool draw(const Surface&, const Image&, Point2D, Point2D, unsigned color, auto emit) { return emit(color); }
    void finish(const Runtime&, auto&, auto) {}
#endif
};
}
