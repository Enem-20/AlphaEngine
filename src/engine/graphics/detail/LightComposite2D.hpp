#pragma once

#include <Alpha/Engine/detail/StaticLightGrid2D.hpp>

namespace Alpha::Engine::detail {
struct LightFieldEncoding2D {
    static constexpr float energyRange = 4.f;
    static constexpr float glareThreshold = .98f;
    static constexpr auto encodedGlare =
        std::uint8_t(glareThreshold * glareThreshold / energyRange * 255.f);
};

struct LightExposure2D {
    Point2D viewpoint;
    const Visibility2D* obstruction;
    const ViewLight2D& eye;
    const LightSource2D& lantern;
    const Visibility2D& shadows;
    Vec3 ambient;
    float pulse;
    PointShadow2D lanternShadow;

    template<bool Shader>
    void shade(const Irradiance2D& sample, Point2D point, float edge, float texel, std::uint8_t* out) const {
        auto d = point - viewpoint;
        float len = d.length();
        float near = eye.proximity(len);
        const float visible = obstruction ? eye.exposure(*obstruction, d, len, near) :
                                            eye.directionalExposure(d, len, near);
        float spot = lantern.sample(point, {});
        if (spot > 0)
            spot *= std::lerp(1 - lanternShadow.opacity, 1.f,
                              shadows.transmission(point - lantern.position, lanternShadow.emitterRadius, texel));
        const float bounce = .58f * near * (1 - visible);
        float dim = (1 - visible - bounce) * std::clamp(eye.peripheral, 0.f, 1.f);
        float lit = visible * (1 + .10f * near) + bounce;
        auto channel = [&](float base, float background, float lamp, float gain) {
            const float energy = std::max(0.f, (base + background) * pulse + spot * lamp);
            const float weight = gain * edge;
            if constexpr (Shader) return energy * weight * weight / LightFieldEncoding2D::energyRange;
            else return std::sqrt(energy) * weight;
        };
        auto byte = [](float v) { return std::uint8_t(std::clamp(v * 255.f, 0.f, 255.f)); };
        float red = channel(sample.light.x, ambient.x, lantern.r, .86f * dim + 1.03f * lit);
        float green = channel(sample.light.y, ambient.y, lantern.g, 1.02f * dim + .98f * lit);
        float blue = channel(sample.light.z, ambient.z, lantern.b, 1.16f * dim + .91f * lit);
        float glow = sample.scatter * (.36f - .17f * visible);
        if constexpr (!Shader) glow += std::max(0.f, red - LightFieldEncoding2D::glareThreshold) * .12f;
        out[0] = byte(red);
        out[1] = byte(green);
        out[2] = byte(blue);
        out[3] = byte(glow);
    }
};

class GlowOverlay2D {
    struct Change {
        unsigned index;
        std::uint8_t value;
    };
    std::vector<Change> changes_;
    std::vector<std::uint8_t> pixels_;
    unsigned revision_{};
    unsigned cols_{}, rows_{};

  public:
    unsigned width() const { return cols_; }
    unsigned height() const { return rows_; }
    TexturePage page() const { return {nullptr, cols_, rows_, revision_, pixels_.data()}; }
    void advance() { if (!++revision_) ++revision_; }
    void restore() {
        if (!changes_.empty()) advance();
        while (!changes_.empty()) {
            auto last = changes_.back();
            pixels_[last.index] = last.value;
            changes_.pop_back();
        }
    }
    std::uint8_t* begin(unsigned cols, unsigned rows) {
        restore();
        advance();
        pixels_.resize(cols * rows * 4);
        cols_ = cols;
        rows_ = rows;
        return pixels_.data();
    }
    void add(unsigned x, unsigned y, float power) {
        if (x >= cols_ || y >= rows_ || !(power >= .5f)) return;
        unsigned index = (y * cols_ + x) * 4 + 3;
        auto& alpha = pixels_[index];
        if (!alpha || alpha == 255) return;
        if (changes_.empty()) advance();
        changes_.push_back({index, alpha});
        alpha = std::uint8_t(std::min(255.f, alpha + power + .5f));
    }
};

class LightComposite2D {
    GlowOverlay2D overlay_;
    Point2D lastDirection_{};
    unsigned width_{}, height_{}, cols_{}, rows_{};
    Material multiply_, glow_, shaderLight_, shaderScatter_;
    std::string requested_;
    const Runtime* runtime_{};
    std::uint64_t revision_{};
    bool programmable_{};
    unsigned l_{}, t_{}, r_{}, b_{};

    static bool configure(Material& material, float scatterPass) {
        return material.setFloat("scatterPass", scatterPass) &&
               material.setFloat("time", 0) && material.setVec4("view", 0, 0, 0, 0) &&
               material.setFloat("energyRange", LightFieldEncoding2D::energyRange) &&
               material.setFloat("glareThreshold", LightFieldEncoding2D::glareThreshold);
    }

  public:
    LightComposite2D() {
        multiply_.blend = "multiply";
        multiply_.filter = "linear";
        glow_.blend = "additive";
        glow_.filter = "linear";
    }
    GlowOverlay2D& glow() { return overlay_; }
    void clearOverlay() {
        overlay_.restore();
    }
    bool selectShader(std::string_view shader, const Runtime* runtime) {
        const auto revision = runtime && !shader.empty() ? runtime->spriteShaderRevision() : 0;
        if (requested_ == shader && runtime_ == runtime && revision_ == revision) return false;
        requested_ = shader;
        runtime_ = runtime;
        revision_ = revision;
        bool available = false;
        if (runtime && !shader.empty()) {
            shaderLight_ = multiply_;
            shaderScatter_ = glow_;
            shaderLight_.shader = requested_;
            shaderScatter_.shader = requested_;
            available = configure(shaderLight_, 0) && configure(shaderScatter_, 1) &&
                        bool(runtime->validateSpriteShader(shaderLight_));
        }
        return std::exchange(programmable_, available) != available;
    }

    void expose(unsigned w, unsigned h, unsigned cols, unsigned rows, const CameraProjection2D& camera,
                const StaticLightGrid2D& grid, const LightExposure2D& exposure, bool rotationOnly) {
        if (programmable_) render<true>(w, h, cols, rows, camera, grid, exposure, rotationOnly);
        else render<false>(w, h, cols, rows, camera, grid, exposure, rotationOnly);
    }

  private:
    template<bool Shader>
    void render(unsigned w, unsigned h, unsigned cols, unsigned rows, const CameraProjection2D& camera,
                const StaticLightGrid2D& grid, const LightExposure2D& exposure, bool rotationOnly) {
        rotationOnly &= cols_ == cols && rows_ == rows;
        width_ = w;
        height_ = h;
        cols_ = cols;
        rows_ = rows;
        auto* out = overlay_.begin(cols, rows);
        l_ = cols;
        t_ = rows;
        r_ = b_ = 0;
        const float dx = 2 * camera.halfWidth / cols, dy = 2 * camera.halfHeight / rows;
        const float texel = std::max(dx, dy);
        const float x0 = camera.centre.x - camera.halfWidth, y0 = camera.centre.y + camera.halfHeight;
        for (unsigned y = 0; y < rows; ++y) {
            float v = (2 * y + 1.f) / rows - 1;
            float py = y0 - (y + .5f) * dy;
            for (unsigned x = 0; x < cols; ++x) {
                Point2D point{x0 + (x + .5f) * dx, py};
                auto d = point - exposure.viewpoint;
                if (!rotationOnly || std::max(lastDirection_.dot(d), exposure.eye.direction.dot(d)) >
                                         (exposure.eye.cutoff - .14f) * d.length()) {
                    float u = (2 * x + 1.f) / cols - 1;
                    float edge = 1 - .57f * std::clamp((u * u + v * v - .38f) / 1.44f, 0.f, 1.f);
                    exposure.shade<Shader>(grid.sample(x, y), point, edge, texel, out);
                }
                if (out[3] || (Shader && out[0] >= LightFieldEncoding2D::encodedGlare)) {
                    l_ = std::min(l_, x);
                    r_ = std::max(r_, x + 1);
                    t_ = std::min(t_, y);
                    b_ = std::max(b_, y + 1);
                }
                out += 4;
            }
        }
        lastDirection_ = exposure.eye.direction;
    }

  public:
    bool draw(GameFrame& frame, int x, int y, const CameraProjection2D& camera, float time) const {
        auto page = frame.bind(overlay_.page());
        if (!page)
            return false;
        const auto* light = programmable_ ? frame.style(Material(shaderLight_)) : &multiply_;
        short l = short(x), t = short(y), r = short(x + width_), b = short(y + height_);
        DrawCommand command{
            {{l, t}, {r, t}, {r, b}, {l, b}},   0xffffff,           0, 0, static_cast<unsigned short>(cols_),
            static_cast<unsigned short>(rows_), {*page, light}};
        if (!frame.submit(command))
            return false;
        if (l_ >= r_ || t_ >= b_)
            return true;
        const auto* glow = &glow_;
        if (programmable_) {
            auto animated = shaderScatter_;
            if (!animated.setFloat("time", time) ||
                !animated.setVec4("view", camera.centre.x, camera.centre.y, camera.halfWidth, camera.halfHeight))
                return false;
            glow = frame.style(std::move(animated));
        }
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
                          {*page, glow}};
        return frame.submit(bloom);
    }

};
}
