#pragma once

#include <Alpha/Engine/FixedVisibility2D.hpp>
#include <Alpha/Engine/GameList.hpp>
#if ALPHA_PS1
#include <Alpha/Engine/detail/FixedLights2D.hpp>
#else
#include <Alpha/Engine/detail/DesktopLights2D.hpp>
#endif

namespace Alpha::Engine {
namespace detail {
#if ALPHA_PS1
template<unsigned Capacity> using PlatformLights2D = FixedLights2D<Capacity>;
#else
template<unsigned> using PlatformLights2D = DesktopLights2D;
#endif
}

template<unsigned Capacity, class Renderer = detail::PlatformLights2D<Capacity>>
class SceneLights2D {
    using Point = Point2D;

  public:
    struct Glow {
        unsigned color{}, core{};
        float brightness{}, seed{};
    };

  private:
    struct Source {
        Point at;
        unsigned rgb;
        float intensity, radius, inner;
        Point direction;
        float cutoff;
        Glow glow;
    };
    struct Scene {
        GameList<Source, Capacity> sources;
        FixedVisibility2D<Capacity> sight;
        Point direction{-1, 0};
        float range{}, nearRadius{}, cutoff{};
        bool dirty{true}, aimChanged{true};
    };
    Scene scene_;
    Renderer renderer_;

  public:
    void clear() {
        scene_.sources.clear();
        scene_.dirty = true;
    }
    bool add(Point p, unsigned rgb, float intensity, float radius, float inner = 0,
             Point direction = {}, float cutoff = -1, Glow glow = {}) {
        if (!scene_.sources.try_push_back({p, rgb, intensity, radius, inner, direction, cutoff, glow}))
            return false;
        scene_.dirty = true;
        return true;
    }
    bool obstacle(Point centre, Point half, bool casts) {
        if (!scene_.sight.add(centre, half)) return false;
        renderer_.obstacle(centre, half, casts);
        scene_.aimChanged = true;
        scene_.dirty = true;
        return true;
    }
    bool load(SpriteBatch2D& batch, float angle, float radius, float nearRadius, float peripheral) {
        scene_.range = std::max(1.f, radius);
        scene_.nearRadius = nearRadius;
        scene_.cutoff = FixedMath::cos12(FixedMath::phaseFromDegrees(angle * -.5f)) / 4096.f;
        scene_.aimChanged = true;
        return renderer_.load(batch, angle, scene_, peripheral);
    }
    void aim(Point source, Point direction) {
        if (source == scene_.sight.origin && direction == scene_.direction) return;
        if (source != scene_.sight.origin) scene_.sight.move(source);
        scene_.direction = direction;
        scene_.aimChanged = true;
    }
    bool visible(Point p) const {
        return scene_.sight.sees(p, scene_.direction, scene_.cutoff, scene_.range, scene_.nearRadius);
    }
    static unsigned tint(unsigned color, unsigned ambient) {
        return Renderer::tint(color, ambient);
    }
    bool draw(SpriteBatch2D& batch, UI::WidgetArea area, const CameraProjection2D& camera,
              Vec3 ambient, Point lantern, unsigned cone, float gain, float strength, float time, auto&& actors) {
        if (!renderer_.draw(scene_, batch, area, camera, ambient, lantern, cone, gain, strength, time, actors))
            return false;
        scene_.dirty = false;
        scene_.aimChanged = false;
        return true;
    }
};
}
