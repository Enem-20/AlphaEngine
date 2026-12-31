#pragma once

#include <Alpha/Contracts/RenderFrame.hpp>
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <limits>

namespace Alpha::Engine::Android {

// Rasterize the fixed 320 x 240 game canvas into an RGBA_8888 window or subregion.
// Keep one raster per device so that packed sprites and fonts only decode on change.
class FixedRaster {
    using Pixel = std::uint32_t;
    using Texel = std::uint16_t;
    static constexpr int maxExtent = 8192;
    static constexpr unsigned pageCount = 4;
    struct Page {
        TexturePage cached;
        Texel pixels[256 * 256];

        const Texel* bind(const TexturePage& texture) noexcept {
            if (texture.pixels) return texture.pixels;
            if (cached != texture) {
                for (unsigned y = 0; y < texture.height; ++y)
                    texture.copyRow(y, pixels + y * texture.width);
                cached = texture;
            }
            return pixels;
        }
    } pages_[pageCount];

    struct Paint {
        const Texel* pixels;
        int pitch;
        bool additive;
        Pixel rgba;
        unsigned r, g, b;

        explicit Paint(const DrawCommand& cmd, const Texel* data, int width)
            : pixels(data), pitch(width), additive(cmd.surface.blend == 1) {
            const unsigned rgb = cmd.color;
            rgba = 0xff000000u | ((rgb & 255) << 16) | (rgb & 0xff00) | ((rgb >> 16) & 255);
            // The fixed renderer uses 0x80 as the identity modulation factor.
            r = (((rgb >> 16) & 255) + 1) >> 1;
            g = (((rgb >> 8) & 255) + 1) >> 1;
            b = ((rgb & 255) + 1) >> 1;
        }
        static Pixel add(Pixel a, Pixel b) noexcept {
            auto channel = [=](unsigned shift) {
                return std::min(255u, ((a >> shift) & 255) + ((b >> shift) & 255)) << shift;
            };
            return 0xff000000u | channel(16) | channel(8) | channel(0);
        }
        void solid(Pixel& out) const noexcept {
            out = additive ? add(out, rgba) : rgba;
        }
        void sample(Pixel& out, Texel pixel) const noexcept {
            if (!pixel) return;
            auto tint = [](unsigned value, unsigned scale) {
                const auto n = value & 31;
                return (((n << 3) | (n >> 2)) * scale) >> 7;
            };
            const Pixel color = 0xff000000u | tint(pixel, r) | (tint(pixel >> 5, g) << 8) |
                                (tint(pixel >> 10, b) << 16);
            out = additive && (pixel & 0x8000) ? add(out, color) : color;
        }
    };

    struct Point { int x, y, u, v; };
    struct Target {
        Pixel* base;
        int width, height, stride;

        Pixel* row(int y) const noexcept { return base + std::size_t(y) * stride; }

        void rectangle(Point a, Point b, const Paint& paint) const noexcept {
            const int left = std::min(a.x, b.x), top = std::min(a.y, b.y);
            const int right = std::max(a.x, b.x), bottom = std::max(a.y, b.y);
            const int x0 = std::max(left, 0), x1 = std::min(right, width);
            const int y0 = std::max(top, 0), y1 = std::min(bottom, height);
            if (x0 >= x1 || y0 >= y1) return;
            if (!paint.pixels) {
                for (int y = y0; y < y1; ++y) {
                    Pixel* line = row(y);
                    if (!paint.additive) std::fill(line + x0, line + x1, paint.rgba);
                    else for (int x = x0; x < x1; ++x) paint.solid(line[x]);
                }
                return;
            }
            // Map pixel centres before clipping. Reversed endpoints flip the sprite.
            std::uint8_t columns[maxExtent];
            for (int x = x0; x < x1; ++x) {
                const int u = ((x - left) * 2 + 1) * (b.u - a.u) / (2 * (right - left));
                columns[x] = static_cast<std::uint8_t>(a.x < b.x ? a.u + u : b.u - 1 - u);
            }
            for (int y = y0; y < y1; ++y) {
                const int v = ((y - top) * 2 + 1) * (b.v - a.v) / (2 * (bottom - top));
                const auto* source = paint.pixels + (a.y < b.y ? a.v + v : b.v - 1 - v) * paint.pitch;
                Pixel* line = row(y);
                for (int x = x0; x < x1; ++x) paint.sample(line[x], source[columns[x]]);
            }
        }

        struct Edge {
            std::int64_t value;
            int dx, dy, threshold;
            // Top-left coverage makes additive light triangles share each edge exactly once.
            Edge(Point a, Point b, int x, int y)
                : value(std::int64_t(b.x - a.x) * (2 * (y - a.y) + 1) -
                        std::int64_t(b.y - a.y) * (2 * (x - a.x) + 1)),
                  dx(2 * (a.y - b.y)), dy(2 * (b.x - a.x)),
                  threshold(dx > 0 || (!dx && dy > 0) ? 0 : 1) {}
        };

        void triangle(Point a, Point b, Point c, const DrawCommand& cmd, const Paint& paint) const noexcept {
            const int x0 = std::max(0, std::min({a.x, b.x, c.x}));
            const int x1 = std::min(width, std::max({a.x, b.x, c.x}));
            const int y0 = std::max(0, std::min({a.y, b.y, c.y}));
            const int y1 = std::min(height, std::max({a.y, b.y, c.y}));
            if (x0 >= x1 || y0 >= y1) return;
            const auto area = std::int64_t(b.x - a.x) * (c.y - a.y) -
                              std::int64_t(b.y - a.y) * (c.x - a.x);
            if (!area) return;
            if (area < 0) std::swap(b, c);
            Edge e0(b, c, x0, y0), e1(c, a, x0, y0), e2(a, b, x0, y0);
            const float inv = 0.5f / float(area < 0 ? -area : area);
            for (int y = y0; y < y1; ++y) {
                Pixel* line = row(y);
                auto i = e0.value, j = e1.value, k = e2.value;
                for (int x = x0; x < x1; ++x, i += e0.dx, j += e1.dx, k += e2.dx) {
                    if (i < e0.threshold || j < e1.threshold || k < e2.threshold) continue;
                    if (!paint.pixels) {
                        paint.solid(line[x]);
                        continue;
                    }
                    const int u = int(float(i * a.u + j * b.u + k * c.u) * inv);
                    const int v = int(float(i * a.v + j * b.v + k * c.v) * inv);
                    paint.sample(line[x], paint.pixels[std::clamp(v, int(cmd.v), cmd.v + cmd.h - 1) * paint.pitch +
                                                       std::clamp(u, int(cmd.u), cmd.u + cmd.w - 1)]);
                }
                e0.value += e0.dy;
                e1.value += e1.dy;
                e2.value += e2.dy;
            }
        }

        void draw(const DrawCommand& cmd, const Paint& paint) const noexcept {
            auto project = [](int x, int size, int extent) {
                return (x * size + (x < 0 ? -extent / 2 : extent / 2)) / extent;
            };
            auto point = [&](unsigned i, int u, int v) {
                return Point{project(cmd.points[i].x, width, 320), project(cmd.points[i].y, height, 240), u, v};
            };
            if (cmd.textured() && cmd.mapping.mapped) {
                auto vertex = [&](unsigned i) {
                    const auto uv = cmd.mapping.corners[i];
                    return point(i, uv.u, uv.v);
                };
                triangle(vertex(0), vertex(1), vertex(2), cmd, paint);
                return;
            }
            const Point a = point(0, cmd.u, cmd.v), b = point(1, cmd.u + cmd.w, cmd.v);
            const Point c = point(2, cmd.u + cmd.w, cmd.v + cmd.h), d = point(3, cmd.u, cmd.v + cmd.h);
            if (a.x == d.x && b.x == c.x && a.y == b.y && c.y == d.y) {
                rectangle(a, c, paint);
                return;
            }
            triangle(a, b, d, cmd, paint);
            triangle(b, c, d, cmd, paint);
        }
    };

public:
    bool render(const RenderFrame& frame, Pixel* rgba, int width, int height, int stride) noexcept {
        if (!rgba || width < 1 || height < 1 || width > maxExtent || height > maxExtent || stride < width ||
            std::size_t(stride) > std::numeric_limits<std::size_t>::max() / sizeof(Pixel) / height ||
            (frame.count && !frame.commands) || !frame.order.valid(frame.count)) return false;
        Target target{rgba, width, height, stride};
        for (int y = 0; y < height; ++y) std::fill_n(target.row(y), width, 0xff000000u);
        const Texel* bound[pageCount]{};
        for (unsigned i = 0; i < frame.count; ++i) {
            const auto& cmd = frame.command(i);
            const Texel* pixels{};
            int pitch{};
            if (cmd.textured()) {
                const unsigned index = cmd.surface.page;
                if (index >= pageCount) return false;
                const auto* texture = frame.texture(index);
                const unsigned right = cmd.u + cmd.w, bottom = cmd.v + cmd.h;
                if (!texture || !cmd.h || right > texture->width || bottom > texture->height) return false;
                if (cmd.mapping.mapped) {
                    for (const auto uv : cmd.mapping.corners)
                        if (uv.u < cmd.u || uv.u > right || uv.v < cmd.v || uv.v > bottom) return false;
                }
                if (!bound[index]) {
                    if (!texture->valid()) return false;
                    bound[index] = pages_[index].bind(*texture);
                }
                pixels = bound[index];
                pitch = int(texture->width);
            }
            target.draw(cmd, Paint(cmd, pixels, pitch));
        }
        return true;
    }
};

inline bool render(const RenderFrame& frame, std::uint32_t* rgba, int width, int height, int stride) noexcept {
    static FixedRaster raster;
    return raster.render(frame, rgba, width, height, stride);
}

}
