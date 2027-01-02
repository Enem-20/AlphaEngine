#pragma once

#include <Alpha/Engine/detail/GpuLight2D.hpp>
#include <Alpha/Engine/detail/FramePixels.hpp>
#include <Alpha/Engine/Runtime.hpp>
#include <type_traits>
#include <utility>

namespace Alpha::Engine::detail {
using LightJobs2D = std::remove_reference_t<decltype(std::declval<Runtime&>().jobs())>;

class GlowOverlay2D {
    struct Change {
        unsigned index;
        std::uint8_t value;
    };
    std::vector<Change> changes_;
    FramePixels pixels_;
    bool dirty_{true};
    float animationFrame_{};

    unsigned revision_{};
    unsigned cols_{}, rows_{};

  public:
    unsigned width() const { return cols_; }
    unsigned height() const { return rows_; }
    TexturePage page() const { return pixels_.page(cols_, rows_, revision_); }
    bool prepare(const auto& style) {
        if constexpr (requires { style.overlayFrame(); }) {
            const float frame = style.overlayFrame();
            if (!dirty_ && animationFrame_ == frame) return false;
            animationFrame_ = frame;
        }
        restore();
        dirty_ = false;
        return true;
    }
    auto bind(GameFrame& frame) const {
        return pixels_.bind(frame, cols_, rows_, revision_);
    }
    void advance() { if (!++revision_) ++revision_; }
    void restore() {
        if (changes_.empty()) return;
        auto& pixels = pixels_.edit();
        advance();
        while (!changes_.empty()) {
            auto last = changes_.back();
            pixels[last.index] = last.value;
            changes_.pop_back();
        }
    }
    std::uint8_t* begin(unsigned cols, unsigned rows, bool preserve = false) {
        if (!preserve && pixels_.shared()) changes_.clear();
        else restore();
        auto& pixels = pixels_.edit(preserve);
        dirty_ = true;
        advance();
        pixels.resize(cols * rows * 4);
        cols_ = cols;
        rows_ = rows;
        return pixels.data();
    }
    void add(unsigned x, unsigned y, float power) {
        if (x >= cols_ || y >= rows_ || !(power >= .5f)) return;
        unsigned index = (y * cols_ + x) * 4 + 3;
        auto& alpha = pixels_.edit()[index];
        if (!alpha || alpha == 255) return;
        if (changes_.empty()) advance();
        changes_.push_back({index, alpha});
        alpha = std::uint8_t(std::min(255.f, alpha + power + .5f));
    }
};

class LightComposite2D {
    GlowOverlay2D overlay_;
    GpuLight2D gpu_;
    Point2D lastDirection_{};
    unsigned width_{}, height_{}, cols_{}, rows_{};
    Material shaderLight_, shaderScatter_;
    std::string requested_;
    const Runtime* runtime_{};
    std::uint64_t revision_{};
    bool programmable_{};
    unsigned l_{}, t_{}, r_{}, b_{};

    static Material surface(const char* blend) {
        Material material;
        material.blend = blend;
        material.filter = "linear";
        return material;
    }
    inline static const Material multiply_ = surface("multiply");
    inline static const Material glow_ = surface("additive");

  public:
    GlowOverlay2D& glow() { return overlay_; }
    bool gridTexture() const { return gpu_.active(); }
    bool prepareOverlay(const auto& style) { return overlay_.prepare(style); }
    void clearOverlay() {
        overlay_.restore();
    }
    bool selectShader(std::string_view shader, const Runtime* runtime) {
        const auto revision = runtime && !shader.empty() ? runtime->spriteShaderRevision() : 0;
        if (requested_ == shader && runtime_ == runtime && revision_ == revision) return false;
        requested_ = shader;
        runtime_ = runtime;
        revision_ = revision;
        gpu_.reset();
        programmable_ = false;
        if (runtime && !shader.empty()) {
            shaderLight_ = multiply_;
            shaderScatter_ = glow_;
            shaderLight_.shader = requested_;
            shaderScatter_.shader = requested_;
            if (LightPasses2D::configure(shaderLight_, 0) && !gpu_.select(shaderLight_, *runtime))
                programmable_ = LightPasses2D::configure(shaderScatter_, 1) && bool(runtime->validateSpriteShader(shaderLight_));
        }
        return true;
    }

    void expose(unsigned w, unsigned h, unsigned cols, unsigned rows, const CameraProjection2D& camera,
                const StaticLightGrid2D& grid, const LightExposure2D& exposure, bool rotationOnly, LightJobs2D* jobs = nullptr) {
        rotationOnly &= !gpu_.active() && cols_ == cols && rows_ == rows;
        width_ = w;
        height_ = h;
        cols_ = cols;
        rows_ = rows;
        if (gpu_.prepare(camera, exposure, cols, rows, grid, overlay_)) return;
        // Both CPU encodings share the same row traversal and worker dispatch.
        render(camera, grid, exposure, rotationOnly, jobs);
    }

  private:
    struct Extent {
        unsigned left, top, right{}, bottom{};
    };

    Extent paintRows(const CameraProjection2D& camera, const StaticLightGrid2D& grid,
                     const LightExposure2D& exposure, bool rotationOnly, std::uint8_t* pixels,
                     unsigned first, unsigned end) const {
        const auto cols = cols_, rows = rows_;
        auto* out = pixels + first * cols * 4;
        Extent bounds{cols, rows};
        const float dx = 2 * camera.halfWidth / cols, dy = 2 * camera.halfHeight / rows;
        const float texel = std::max(dx, dy);
        const float x0 = camera.centre.x - camera.halfWidth, y0 = camera.centre.y + camera.halfHeight;
        for (unsigned y = first; y < end; ++y) {
            float v = (2 * y + 1.f) / rows - 1;
            float py = y0 - (y + .5f) * dy;
            for (unsigned x = 0; x < cols; ++x) {
                Point2D point{x0 + (x + .5f) * dx, py};
                auto d = point - exposure.viewpoint;
                if (!rotationOnly || std::max(lastDirection_.dot(d), exposure.eye.direction.dot(d)) >
                                         (exposure.eye.cutoff - .14f) * d.length()) {
                    float u = (2 * x + 1.f) / cols - 1;
                    float edge = 1 - .57f * std::clamp((u * u + v * v - .38f) / 1.44f, 0.f, 1.f);
                    exposure.shade(programmable_, grid.sample(x, y), point, edge, texel, out);
                }
                if (out[3] || (programmable_ && out[0] >= LightFieldEncoding2D::encodedGlare)) {
                    bounds.left = std::min(bounds.left, x);
                    bounds.right = std::max(bounds.right, x + 1);
                    bounds.top = std::min(bounds.top, y);
                    bounds.bottom = y + 1;
                }
                out += 4;
            }
        }
        return bounds;
    }

    void render(const CameraProjection2D& camera, const StaticLightGrid2D& grid,
                const LightExposure2D& exposure, bool rotationOnly, LightJobs2D* jobs) {
        auto* pixels = overlay_.begin(cols_, rows_, rotationOnly);
        auto paint = [&](unsigned first, unsigned end) {
            return paintRows(camera, grid, exposure, rotationOnly, pixels, first, end);
        };
        // Workers only write disjoint rows. Retain the previous direction until
        // the last worker has finished reading the rotation mask.
        Extent total{cols_, rows_};
        bool complete = false;
        if (jobs && cols_ * rows_ >= 8192 && jobs->workerCount() > 1) {
            Extent parts[16];
            const auto count = std::min<unsigned>(std::size(parts), rows_);
            if (jobs->parallelFor(count, [&](std::size_t i) {
                    parts[i] = paint(i * rows_ / count, (i + 1) * rows_ / count);
                }, 1)) {
                for (unsigned i = 0; i < count; ++i) {
                    total.left = std::min(total.left, parts[i].left);
                    total.top = std::min(total.top, parts[i].top);
                    total.right = std::max(total.right, parts[i].right);
                    total.bottom = std::max(total.bottom, parts[i].bottom);
                }
                complete = true;
            }
        }
        if (!complete) total = paint(0, rows_);
        l_ = total.left;
        t_ = total.top;
        r_ = total.right;
        b_ = total.bottom;
        lastDirection_ = exposure.eye.direction;
    }

  public:
    bool draw(GameFrame& frame, int x, int y, const CameraProjection2D& camera, float time) const {
        auto page = overlay_.bind(frame);
        if (!page)
            return false;
        const auto* surface = programmable_ ? frame.style(Material(shaderLight_)) : &multiply_;
        short l = short(x), t = short(y), r = short(x + width_), b = short(y + height_);
        DrawCommand command{
            {{l, t}, {r, t}, {r, b}, {l, b}}, 0xffffff, 0, 0, static_cast<unsigned short>(overlay_.width()),
            static_cast<unsigned short>(overlay_.height()), {*page, surface}};
        if (gpu_.active()) return gpu_.draw(frame, command, time);
        if (!frame.submit(command))
            return false;
        if (l_ >= r_ || t_ >= b_)
            return true;
        const auto* glow = &glow_;
        if (programmable_) {
            auto animated = shaderScatter_;
            if (!animated.setFloat(light::time, time) ||
                !animated.setVec4(light::view, camera.centre.x, camera.centre.y, camera.halfWidth, camera.halfHeight))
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
