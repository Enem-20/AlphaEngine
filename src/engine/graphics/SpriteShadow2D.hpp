#pragma once

#include <Alpha/Engine/Game.hpp>
#include <Alpha/Engine/Visibility2D.hpp>
#include <vector>

namespace Alpha::Engine {
class SpriteShadow2D {
    struct Patch {
        float left, top, right, bottom;
    };
    std::vector<Patch> patches_;

    static std::vector<float> edges(float origin, float span, unsigned size) {
        std::vector<float> result{0, 1};
        const float from = origin * size;
        const float step = span * size;
        if (!std::isfinite(from) || !std::isfinite(from + step) || step == 0) return result;
        const unsigned left = unsigned(std::clamp(std::floor(std::min(from, from + step)), 0.f, float(size)));
        const unsigned right = unsigned(std::clamp(std::ceil(std::max(from, from + step)), 0.f, float(size)));
        for (unsigned i = left + 1; i < right; ++i) {
            const float t = (i - from) / step;
            if (t > 0 && t < 1) result.push_back(t);
        }
        std::ranges::sort(result);
        return result;
    }

  public:
    static Result<SpriteShadow2D> make(const Texture& texture, float u, float v, float du, float dv,
                                       float alpha = 1) {
        if (!texture.width || !texture.height || texture.pixels.size() / 4 / texture.width < texture.height ||
            !std::isfinite(u) || !std::isfinite(v) || !std::isfinite(u + du) || !std::isfinite(v + dv) ||
            !std::isfinite(alpha) || du == 0 || dv == 0)
            return fail("Invalid sprite shadow source");
        SpriteShadow2D result;
        if (alpha < .5f) return result;
        const auto xs = edges(u, du, texture.width);
        const auto ys = edges(v, dv, texture.height);
        const auto index = [](float offset, float scale, float at, unsigned size) {
            return unsigned(std::clamp((offset + scale * at) * size, 0.f, float(size - 1)));
        };
        std::vector<unsigned> columns;
        columns.reserve(xs.size() - 1);
        for (unsigned x = 0; x + 1 < xs.size(); ++x)
            columns.push_back(index(u, du, (xs[x] + xs[x + 1]) * .5f, texture.width));
        std::vector<std::size_t> previous, next;
        for (unsigned y = 0; y + 1 < ys.size(); ++y) {
            const auto row = std::size_t(index(v, dv, (ys[y] + ys[y + 1]) * .5f, texture.height)) * texture.width * 4;
            auto opaque = [&](unsigned x) { return texture.pixels[row + columns[x] * 4 + 3] * alpha >= 127.5f; };
            auto last = previous.begin();
            for (unsigned x = 0; x < columns.size();) {
                if (!opaque(x)) {
                    ++x;
                    continue;
                }
                const float left = xs[x++];
                while (x < columns.size() && opaque(x)) ++x;
                const float right = xs[x];
                auto& patches = result.patches_;
                while (last != previous.end() && patches[*last].left < left) ++last;
                if (last != previous.end() && patches[*last].left == left && patches[*last].right == right) {
                    patches[*last].bottom = ys[y + 1];
                    next.push_back(*last++);
                } else {
                    next.push_back(patches.size());
                    patches.push_back({left, ys[y], right, ys[y + 1]});
                }
            }
            previous.swap(next);
            next.clear();
        }
        return result;
    }

    static Result<SpriteShadow2D> load(const auto& resources, const Material& material, unsigned frame) {
        Material base;
        if (!material.source.empty()) {
            auto source = resources.template load<Material>(material.source);
            if (source) base = **source;
        }
        const auto& path = material.texture.empty() ? base.texture : material.texture;
        auto image = resources.template load<Texture>(path);
        if (!image) return fail(image.error());
        const float u = base.offsetU + (material.offsetU + frame * material.scaleU) * base.scaleU;
        const float v = base.offsetV + material.offsetV * base.scaleV;
        return make(**image, u, v, material.scaleU * base.scaleU, material.scaleV * base.scaleV, material.a * base.a);
    }

    void place(std::vector<Occluder2D>& output, Point2D centre, Point2D size, bool mirrored = false) const {
        if (!(size.x > 0 && size.y > 0)) return;
        for (const auto& patch : patches_) {
            const float x = ((patch.left + patch.right) * .5f - .5f) * size.x;
            const float y = (.5f - (patch.top + patch.bottom) * .5f) * size.y;
            const Point2D half{(patch.right - patch.left) * size.x * .5f,
                               (patch.bottom - patch.top) * size.y * .5f};
            output.push_back({centre + Point2D{mirrored ? -x : x, y}, half});
        }
    }
};
}
