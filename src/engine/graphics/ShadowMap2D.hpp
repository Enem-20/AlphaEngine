#pragma once

#include <Alpha/Engine/LightField2D.hpp>
#include <Alpha/Engine/Visibility2D.hpp>
#include <Alpha/Engine/LightShaft2D.hpp>

namespace Alpha::Engine {
class ShadowMap2D {
    struct Sample {
        Point2D point;
        Vec3 light;
        float edge, scatter{};
    };
    std::vector<Sample> samples_;
    std::vector<std::uint8_t> pixels_;
    unsigned width_{}, height_{}, revision_{};
    CameraProjection2D last_{};
    Material multiply_, glow_;
    unsigned l_{}, t_{}, r_{}, b_{};

    void illuminate(const LightShaft2D& shaft, std::span<const Occluder2D> blockers,
                    float x0, float y0, float dx, float dy) {
        if (!shaft.valid() || !shaft.intensity) return;
        const auto start = shaft.origin;
        const float r = float(shaft.color >> 16 & 255) / 255;
        const float g = float(shaft.color >> 8 & 255) / 255;
        const float b = float(shaft.color & 255) / 255;
        for (unsigned y = 0; y < rows_; ++y) {
            const float offsetY = start.y - (y0 - (y + .5f) * dy);
            if (offsetY < -shaft.apertureHeight || offsetY >= shaft.drop) continue;
            const bool pane = offsetY < 0;
            const float depth = std::max(0.f, offsetY);
            float t = depth / shaft.drop;
            float centre = start.x + depth * shaft.slope;
            float blur = dx * .65f + t * .48f;
            float radius = shaft.halfWidth + blur;
            float gain = shaft.intensity * (1 - t) * (1 - t) * (pane ? 2.2f : 1.35f);
            if (pane) gain *= ViewLight2D::smooth((shaft.apertureHeight + offsetY) / .25f);
            auto column = [&](float x) {
                return unsigned(std::clamp((x - x0) / dx, 0.f, float(cols_)));
            };
            unsigned end = std::min(cols_, column(centre + radius) + 1);
            for (unsigned x = column(centre - radius); x < end; ++x) {
                auto& s = samples_[y * cols_ + x];
                float offset = s.point.x - centre;
                float power = gain * ViewLight2D::smooth((radius - std::abs(offset)) / (2 * blur));
                if (power <= 0) continue;
                for (const auto& box : blockers) {
                    float top = std::max(0.f, start.y - box.centre.y - box.half.y);
                    float bottom = std::min(depth, start.y - box.centre.y + box.half.y);
                    if (top >= bottom) continue;
                    float mid = start.x + offset + shaft.slope * ((top + bottom) * .5f);
                    float width = box.half.x + std::abs(shaft.slope) * ((bottom - top) * .5f);
                    power *= ViewLight2D::smooth(.5f + (std::abs(mid - box.centre.x) - width) / blur);
                    if (power <= 0) break;
                }
                s.light.x += power * r;
                s.light.y += power * g;
                s.light.z += power * b;
                s.scatter += power * (pane ? 2.2f : 1.f);
            }
        }
    }

  public:
    ShadowMap2D() {
        multiply_.blend = "multiply";
        multiply_.filter = "linear";
        glow_.blend = "additive";
        glow_.filter = "linear";
    }
    bool changed(unsigned w, unsigned h, const CameraProjection2D& cam) const {
        return w != width_ || h != height_ || cam.centre != last_.centre ||
               cam.halfHeight != last_.halfHeight || cam.halfWidth != last_.halfWidth;
    }
    void bake(unsigned w, unsigned h, const CameraProjection2D& cam, Vec3 ambient,
              std::span<const LightSource2D> lamps, std::span<const Occluder2D> solids, float shadow = .84f,
              std::span<const LightShaft2D> shafts = {}) {
        width_ = w;
        height_ = h;
        last_ = cam;
        float scale = std::min(1.f, 256.f / std::max(1u, std::max(w, h)));
        int cols = std::max(1, int(w * scale)), rows = std::max(1, int(h * scale));
        samples_.resize(rows * cols);
        pixels_.resize(rows * cols * 4);
        float dx = 2 * cam.halfWidth / cols, dy = 2 * cam.halfHeight / rows;
        float x0 = cam.centre.x - cam.halfWidth, y0 = cam.centre.y + cam.halfHeight;
        for (int y = 0; y < rows; y++)
            for (int x = 0; x < cols; x++) {
                float u = (2 * x + 1.f) / cols - 1, v = (2 * y + 1.f) / rows - 1;
                samples_[y * cols + x] = {{x0 + (x + .5f) * dx, y0 - (y + .5f) * dy},
                                          ambient,
                                          1 - .57f * std::clamp((u * u + v * v - .38f) / 1.44f, 0.f, 1.f)};
            }
        for (auto& lamp : lamps) {
            Visibility2D map;
            map.cast(lamp.position, solids, lamp.radius);
            int x1 = std::max(0, int((lamp.position.x - lamp.radius - x0) / dx));
            int x2 = std::min(cols, 1 + int((lamp.position.x + lamp.radius - x0) / dx));
            int y1 = std::max(0, int((y0 - lamp.position.y - lamp.radius) / dy));
            int y2 = std::min(rows, 1 + int((y0 - lamp.position.y + lamp.radius) / dy));
            for (int y = y1; y < y2; ++y)
                for (int x = x1; x < x2; ++x) {
                    auto& s = samples_[y * cols + x];
                    auto delta = s.point - lamp.position;
                    float power = lamp.sample(s.point, {});
                    if (power <= 0)
                        continue;
                    power *= 1 - shadow * (1 - map.clear(delta, .16f));
                    s.light.x += lamp.r * power;
                    s.light.y += lamp.g * power;
                    s.light.z += lamp.b * power;
                }
        }
        cols_ = cols;
        rows_ = rows;
        for (const auto& shaft : shafts) illuminate(shaft, solids, x0, y0, dx, dy);
    }
    void expose(const Visibility2D& vision, const ViewLight2D& eye, const LightSource2D& lantern,
                const Visibility2D& shadows, float pulse = 1) {
        auto* out = pixels_.data();
        l_ = cols_;
        t_ = rows_;
        r_ = b_ = 0;
        for (const auto& s : samples_) {
            auto d = s.point - vision.origin;
            float len = d.length();
            float near = eye.proximity(len);
            float visible = eye.exposure(vision, d, len, near);
            float spot = lantern.sample(s.point, {});
            if (spot > 0)
                spot *= .16f + .84f * shadows.filtered(s.point - lantern.position, .25f);
            const float bounce = .58f * near * (1 - visible);
            float dim = (1 - visible - bounce) * std::clamp(eye.peripheral, 0.f, 1.f);
            float lit = visible * (1 + .10f * near) + bounce;
            auto channel = [&](float base, float lamp, float gain) {
                return std::sqrt(std::max(0.f, base * pulse + spot * lamp)) * gain * s.edge;
            };
            auto byte = [](float v) { return std::uint8_t(std::clamp(v * 255.f, 0.f, 255.f)); };
            float red = channel(s.light.x, lantern.r, .86f * dim + 1.03f * lit);
            float green = channel(s.light.y, lantern.g, 1.02f * dim + .98f * lit);
            float blue = channel(s.light.z, lantern.b, 1.16f * dim + .91f * lit);
            float glow = std::max(0.f, red - .98f) * .12f + s.scatter * (.33f + .09f * visible);
            if (glow > .004f) {
                auto i = unsigned((out - pixels_.data()) / 4);
                unsigned x = i % cols_, y = i / cols_;
                l_ = std::min(l_, x);
                r_ = std::max(r_, x + 1);
                t_ = std::min(t_, y);
                b_ = std::max(b_, y + 1);
            }
            *out++ = byte(red);
            *out++ = byte(green);
            *out++ = byte(blue);
            *out++ = byte(glow);
        }
        if (!++revision_)
            ++revision_;
    }
    bool draw(GameFrame& frame, int x, int y) const {
        auto page = frame.bind({nullptr, cols_, rows_, revision_, pixels_.data()});
        if (!page)
            return false;
        short l = short(x), t = short(y), r = short(x + width_), b = short(y + height_);
        DrawCommand command{
            {{l, t}, {r, t}, {r, b}, {l, b}},   0xffffff,           0, 0, static_cast<unsigned short>(cols_),
            static_cast<unsigned short>(rows_), {*page, &multiply_}};
        if (!frame.submit(command))
            return false;
        if (l_ >= r_ || t_ >= b_)
            return true;
        auto edge = [](int start, unsigned extent, unsigned n, unsigned total) {
            return short(start + int((extent * n + total / 2) / total));
        };
        auto x0 = edge(x, width_, l_, cols_), x1 = edge(x, width_, r_, cols_);
        auto y0 = edge(y, height_, t_, rows_), y1 = edge(y, height_, b_, rows_);
        DrawCommand bloom{{{x0, y0}, {x1, y0}, {x1, y1}, {x0, y1}},
                          0xffebcc,
                          static_cast<unsigned char>(l_),
                          static_cast<unsigned char>(t_),
                          static_cast<unsigned short>(r_ - l_),
                          static_cast<unsigned short>(b_ - t_),
                          {*page, &glow_}};
        return frame.submit(bloom);
    }

  private:
    unsigned cols_{}, rows_{};
};
}
