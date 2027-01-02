#pragma once

#include <Alpha/Engine/LightSettings2D.hpp>
#include <Alpha/Engine/detail/LightComposite2D.hpp>
#include <Alpha/Engine/detail/ShaftLighting2D.hpp>

namespace Alpha::Engine {
class ShadowMap2D {
    detail::StaticLightGrid2D grid_;
    detail::PointLights2D points_;
    detail::ShaftLighting2D shafts_;
    detail::LightComposite2D composite_;
    unsigned width_{}, height_{}, cols_{}, rows_{};
    CameraProjection2D last_{};
    Vec3 ambient_{};
    StaticLightShadows2D shadows_;

  public:
    unsigned refreshedSamples() const { return grid_.refreshed(); }

    float scatterAt(Point2D world) const {
        if (!cols_ || !rows_ || last_.halfWidth <= 0 || last_.halfHeight <= 0) return 0;
        auto p = last_.project(world, 0, 0, float(cols_), float(rows_));
        if (!(p.x >= 0 && p.y >= 0 && p.x < cols_ && p.y < rows_)) return 0;
        return grid_.sample(unsigned(p.x), unsigned(p.y)).scatter;
    }
    bool changed(unsigned w, unsigned h, const CameraProjection2D& cam) const {
        return w != width_ || h != height_ || cam.centre != last_.centre ||
               cam.halfHeight != last_.halfHeight || cam.halfWidth != last_.halfWidth;
    }
    bool setAmbient(Vec3 value) {
        if (value.x == ambient_.x && value.y == ambient_.y && value.z == ambient_.z) return false;
        ambient_ = value;
        return true;
    }
    void update(unsigned w, unsigned h, const CameraProjection2D& cam,
                std::span<const LightSource2D> lamps, std::span<const Occluder2D> solids,
                std::span<const LightShaft2D> shafts, bool dirty, StaticLightShadows2D shadows) {
        dirty |= !cols_ || points_.size() != lamps.size() || shadows != shadows_;
        shadows_ = shadows;
        width_ = w;
        height_ = h;
        last_ = cam;
        constexpr float maxResolution = 256;
        float scale = std::min(1.f, maxResolution / std::max(1u, std::max(w, h)));
        cols_ = std::max(1u, unsigned(w * scale));
        rows_ = std::max(1u, unsigned(h * scale));
        if (dirty) points_.prepare(lamps, solids);
        grid_.update(cols_, rows_, cam, dirty, [&](const detail::LightRegion2D& region) {
            points_.paint(region, lamps, shadows.points);
            for (const auto& shaft : shafts) shafts_.paint(region, shaft, solids, shadows.shaftSpread);
        });
    }
    void update(unsigned w, unsigned h, const CameraProjection2D& cam,
                std::span<const LightSource2D> lamps, std::span<const Occluder2D> solids,
                std::span<const LightShaft2D> shafts, bool dirty, float shadow = .84f) {
        update(w, h, cam, lamps, solids, shafts, dirty, StaticLightShadows2D{{shadow}});
    }
    void bake(unsigned w, unsigned h, const CameraProjection2D& cam, Vec3 ambient,
              std::span<const LightSource2D> lamps, std::span<const Occluder2D> solids, float shadow = .84f,
              std::span<const LightShaft2D> shafts = {}) {
        setAmbient(ambient);
        update(w, h, cam, lamps, solids, shafts, true, shadow);
    }
    auto& glow() { return composite_.glow(); }
    Point2D glowPosition(Point2D world) const {
        auto p = last_.project(world, 0, 0, float(cols_), float(rows_));
        return composite_.gridTexture() ? p + grid_.fraction() : p;
    }
    unsigned glowRows() const { return rows_; }
    bool prepareOverlay(const auto& style) { return composite_.prepareOverlay(style); }
    void clearOverlay() { composite_.clearOverlay(); }
    bool selectShader(std::string_view shader, const Runtime* runtime) { return composite_.selectShader(shader, runtime); }
    void expose(const Visibility2D& vision, const ViewLight2D& eye, const LightSource2D& lantern,
                const Visibility2D& shadows, float pulse = 1, bool rotationOnly = false,
                PointShadow2D lanternShadow = {.95f, .18f}) {
        const detail::LightExposure2D exposure{vision.origin, &vision, eye, lantern, shadows, ambient_, pulse, lanternShadow};
        composite_.expose(width_, height_, cols_, rows_, last_, grid_, exposure, rotationOnly);
    }
    void exposeDirectional(Point2D viewpoint, const ViewLight2D& eye, const LightSource2D& lantern,
                           const Visibility2D& shadows, float pulse = 1, bool rotationOnly = false,
                           PointShadow2D lanternShadow = {.95f, .18f}, detail::LightJobs2D* jobs = nullptr) {
        const detail::LightExposure2D exposure{viewpoint, nullptr, eye, lantern, shadows, ambient_, pulse, lanternShadow};
        composite_.expose(width_, height_, cols_, rows_, last_, grid_, exposure, rotationOnly, jobs);
    }
    bool draw(GameFrame& frame, int x, int y, float time = 0) const { return composite_.draw(frame, x, y, last_, time); }
};
}
