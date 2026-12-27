#pragma once

#include <Alpha/Engine/LightSettings2D.hpp>
#include <Alpha/Engine/FixedVisibility2D.hpp>
#include <Alpha/Engine/GameList.hpp>
#include <Alpha/Engine/LightShaft2D.hpp>
#include <span>
#include <type_traits>
#if ALPHA_PS1
#include <Alpha/Engine/detail/FixedLights2D.hpp>
#else
#include <Alpha/Engine/detail/DesktopLights2D.hpp>
#endif

namespace Alpha::Engine {
namespace detail {
#if ALPHA_PS1
template<unsigned Capacity, unsigned Shafts> using PlatformLights2D = FixedLights2D<Capacity, Shafts>;
#else
template<unsigned, unsigned> using PlatformLights2D = DesktopLights2D;
#endif
}

template<unsigned Capacity, class Renderer = void, unsigned ShaftCapacity = 1>
class SceneLights2D {
    using Point = Point2D;

  public:
    template<unsigned N> using WithShaftCapacity = SceneLights2D<Capacity, Renderer, N>;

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
        GameList<LightShaft2D, ShaftCapacity> shafts;
        FixedVisibility2D<Capacity> sight;
        Point direction{-1, 0};
        float range{}, nearRadius{}, cutoff{};
        bool dirty{true}, aimChanged{true};
    };
    Scene scene_;
    using Backend = std::conditional_t<std::is_void_v<Renderer>,
                                       detail::PlatformLights2D<Capacity, ShaftCapacity>, Renderer>;
    Backend renderer_;

  public:
    void clear() {
        scene_.shafts.clear();
        clearSources();
    }
    void clearObstacles() {
        scene_.sight.clear();
        if constexpr (requires { renderer_.clearObstacles(); }) renderer_.clearObstacles();
        scene_.aimChanged = scene_.dirty = true;
    }
    void clearSources() {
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
    bool shaft(LightShaft2D beam) {
        if (!beam.valid() || !scene_.shafts.try_push_back(beam)) return false;
        scene_.dirty = true;
        return true;
    }
    bool obstacle(Point centre, Point half, bool casts, bool blocksSight = true) {
        if (half.x < 0 || half.y < 0) return false;
        if (blocksSight && !scene_.sight.add(centre, half)) return false;
        if constexpr (requires { renderer_.obstacle(centre, half, casts); })
            renderer_.obstacle(centre, half, casts);
        scene_.aimChanged = true;
        scene_.dirty = true;
        return true;
    }
    void spriteShadows(std::span<const Occluder2D> shapes) {
        if constexpr (requires { renderer_.spriteShadows(shapes); }) renderer_.spriteShadows(shapes);
    }
  private:
    void setView(float angle, float radius, float nearRadius) {
        scene_.range = std::max(1.f, radius);
        scene_.nearRadius = nearRadius;
        scene_.cutoff = FixedMath::cos12(FixedMath::phaseFromDegrees(angle * -.5f)) / 4096.f;
        scene_.aimChanged = true;
    }
  public:
    bool configure(float angle, float radius, float nearRadius, float peripheral) {
        setView(angle, radius, nearRadius);
        if constexpr (requires { renderer_.configure(angle); })
            return renderer_.configure(angle);
        else
            return renderer_.load(scene_, peripheral);
    }
    bool load(SpriteBatch2D& batch, float angle, float radius, float nearRadius, float peripheral) {
        setView(angle, radius, nearRadius);
        if constexpr (requires { renderer_.loadBatch(batch, angle); })
            return renderer_.loadBatch(batch, angle);
        else
            return renderer_.load(scene_, peripheral);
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
        if constexpr (requires { Backend::tint(color, ambient); }) return Backend::tint(color, ambient);
        return color;
    }
    bool draw(SpriteBatch2D& batch, UI::WidgetArea area, const CameraProjection2D& camera,
              Point lantern, const auto& style, auto&& actors) {
        if (!renderer_.draw(scene_, batch, area, camera, lantern, style, actors))
            return false;
        scene_.dirty = false;
        scene_.aimChanged = false;
        return true;
    }
};
}
