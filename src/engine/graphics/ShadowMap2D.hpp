#pragma once

#include <Alpha/Engine/LightField2D.hpp>
#include <Alpha/Engine/Visibility2D.hpp>

namespace Alpha::Engine {
class ShadowMap2D {
    struct Sample {
        Point2D point;
        Vec3 light;
        float edge;
    };
    std::vector<Sample> samples_;
    std::vector<std::uint8_t> pixels_;
    unsigned width_{}, height_{}, revision_{};
    CameraProjection2D last_{};
    Material multiply_, glow_;
    unsigned l_{}, t_{}, r_{}, b_{};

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
              std::span<const LightSource2D> lamps, std::span<const Occluder2D> solids, float shadow = .84f) {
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
                                          1 - .42f * std::clamp((u * u + v * v - .42f) / 1.38f, 0.f, 1.f)};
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
            float near = std::clamp(2.3f - 2 * len / std::max(.01f, eye.nearRadius), 0.f, 1.f);
            float cone = std::clamp((eye.direction.dot(d) / std::max(len, .001f) - eye.cutoff + .14f) * 4.55f,
                                    0.f, 1.f);
            float reach = std::clamp((eye.range - len) / std::max(.01f, .31f * eye.range), 0.f, 1.f);
            float visible = std::max(near, cone * reach > 0 ? cone * reach * vision.clear(d, .36f) : 0.f);
            float spot = lantern.sample(s.point, {});
            if (spot > 0)
                spot *= .16f + .84f * shadows.clear(s.point - lantern.position);
            float dim = (1 - visible) * eye.peripheral;
            float lit = visible * (1 + .34f * near);
            auto channel = [&](float base, float lamp, float gain) {
                return std::sqrt(std::max(0.f, base * pulse + spot * lamp)) * gain * s.edge;
            };
            auto byte = [](float v) { return std::uint8_t(std::clamp(v * 255.f, 0.f, 255.f)); };
            float red = channel(s.light.x, lantern.r, .90f * dim + 1.08f * lit);
            float green = channel(s.light.y, lantern.g, 1.04f * dim + .91f * lit);
            float blue = channel(s.light.z, lantern.b, 1.1f * dim + .73f * lit);
            float glow = std::max(0.f, red - .95f) * .19f;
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
                          0xffb564,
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
