#pragma once

#include <Alpha/Engine/Game.hpp>
#include <Alpha/Engine/Visibility2D.hpp>
#include <Alpha/Engine/detail/MaterialSampling.hpp>
#include <vector>

namespace Alpha::Engine {
class SpriteShadow2D {
    struct Patch {
        float left, top, right, bottom;
    };
    std::vector<Patch> patches_;
    static constexpr unsigned coarseSide = 16;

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

    bool trace(std::span<const float> xs, std::span<const float> ys, const auto& opaque) {
        std::vector<std::size_t> previous, next;
        for (unsigned y = 0; y + 1 < ys.size(); ++y) {
            auto row = opaque(y);
            auto last = previous.begin();
            for (unsigned x = 0; x + 1 < xs.size();) {
                if (!row(x)) {
                    ++x;
                    continue;
                }
                const float left = xs[x++];
                while (x + 1 < xs.size() && row(x)) ++x;
                const float right = xs[x];
                auto& patches = patches_;
                while (last != previous.end() && patches[*last].left < left) ++last;
                if (last != previous.end() && patches[*last].left == left && patches[*last].right == right) {
                    patches[*last].bottom = ys[y + 1];
                    next.push_back(*last++);
                } else {
                    if (patches.size() == maxPatches) return false;
                    next.push_back(patches.size());
                    patches.push_back({left, ys[y], right, ys[y + 1]});
                }
            }
            previous.swap(next);
            next.clear();
        }
        return true;
    }

    void traceCoarse(std::span<const float> xs, std::span<const float> ys, const auto& opaque) {
        const unsigned width = std::min<std::size_t>(coarseSide, xs.size() - 1);
        const unsigned height = std::min<std::size_t>(coarseSide, ys.size() - 1);
        std::array<float, coarseSide + 1> columns, rows;
        std::array<std::size_t, coarseSide + 1> xIndices, yIndices;
        for (unsigned x = 0; x <= width; ++x) {
            xIndices[x] = (xs.size() - 1) * x / width;
            columns[x] = xs[xIndices[x]];
        }
        for (unsigned y = 0; y <= height; ++y) {
            yIndices[y] = (ys.size() - 1) * y / height;
            rows[y] = ys[yIndices[y]];
        }
        patches_.clear();
        trace({columns.data(), width + 1}, {rows.data(), height + 1}, [&](unsigned y) {
            std::array<double, coarseSide> coverage{};
            for (auto sy = yIndices[y]; sy < yIndices[y + 1]; ++sy) {
                const auto sourceRow = opaque(sy);
                const double dy = double(ys[sy + 1]) - ys[sy];
                for (unsigned x = 0; x < width; ++x) {
                    for (auto sx = xIndices[x]; sx < xIndices[x + 1]; ++sx)
                        if (sourceRow(sx)) coverage[x] += (double(xs[sx + 1]) - xs[sx]) * dy;
                }
            }
            return [&, y, coverage](unsigned x) {
                const double area = (double(columns[x + 1]) - columns[x]) * (double(rows[y + 1]) - rows[y]);
                return coverage[x] >= area * .5;
            };
        });
    }

  public:
    static constexpr unsigned maxPatches = coarseSide * (coarseSide / 2);

    static Result<SpriteShadow2D> make(const Texture& texture, float u, float v, float du, float dv,
                                       float alpha = 1) {
        if (!texture.width || !texture.height || texture.pixels.size() / 4 / texture.width < texture.height ||
            !std::isfinite(u) || !std::isfinite(v) || !std::isfinite(u + du) || !std::isfinite(v + dv) ||
            !detail::validMaterialTint(alpha))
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
        const auto opaque = [&](unsigned y) {
            const auto row = std::size_t(index(v, dv, (ys[y] + ys[y + 1]) * .5f, texture.height)) * texture.width * 4;
            return [&, row](unsigned x) { return texture.pixels[row + columns[x] * 4 + 3] * alpha >= 127.5f; };
        };
        if (!result.trace(xs, ys, opaque)) result.traceCoarse(xs, ys, opaque);
        return result;
    }

    static Result<SpriteShadow2D> load(const auto& resources, const Material& material, unsigned frame) {
        auto images = detail::resolveMaterialImages(resources, material.sourceRef(), material.textureRef());
        if (!images) return fail(std::move(images).error());
        if (!images->texture) return fail("Missing sprite shadow texture");
        std::array uv{float(frame), 0.f, 1.f, 1.f};
        if (auto status = detail::composeMaterialUV(uv, material); !status) return fail(std::move(status).error());
        float alpha = material.a;
        if (images->base) {
            if (auto status = detail::composeMaterialUV(uv, *images->base); !status) return fail(std::move(status).error());
            if (!detail::validMaterialTint(alpha) || !detail::validMaterialTint(images->base->a))
                return fail("Material tint must be in [0, 1]");
            alpha *= images->base->a;
        }
        return make(*images->texture, uv[0], uv[1], uv[2], uv[3], alpha);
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
