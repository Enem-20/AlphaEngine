#pragma once

#include <Alpha/Engine/Game.hpp>
#include <Alpha/Engine/CameraProjection2D.hpp>
#include <span>
#include <vector>

namespace Alpha::Engine {
struct PointShadow2D {
    float opacity{.95f}, emitterRadius{.14f};
    bool operator==(const PointShadow2D&) const = default;
};

struct HeightField2D {
    int x{}, y{}, width{}, height{};
    std::span<const unsigned short> tiles;

    bool solid(Point2D p, unsigned threshold = 127) const {
        float u = p.x - x, v = p.y - y;
        if (!(u >= 0 && u < width && v >= 0 && v < height))
            return false;
        size_t index = size_t(v) * width + int(u);
        if (index >= tiles.size() || (tiles[index] & 255) <= threshold)
            return false;
        u -= int(u);
        v -= int(v);
        switch (tiles[index] >> 8) {
        case 2:
            return u >= v;
        case 3:
            return v >= u;
        case 4:
            return u + v >= 1;
        case 5:
            return u + v <= 1;
        default:
            return true;
        }
    }

    bool occluded(Point2D source, Point2D target) const {
        auto d = target - source;
        int count = std::min(128, int(std::ceil(4 * std::max(std::abs(d.x), std::abs(d.y)))));
        for (int i = 1; i < count; ++i)
            if (solid(source + d * (float(i) / count)))
                return true;
        return false;
    }
};

struct LightSource2D {
    Point2D position{};
    float r{1}, g{1}, b{1}, intensity{1}, inner{}, radius{1};
    Point2D direction{};
    float cutoff{-1};
    std::span<const Point2D> polygon{};

    bool same(const LightSource2D& other) const {
        return position == other.position && r == other.r && g == other.g && b == other.b &&
               intensity == other.intensity && inner == other.inner && radius == other.radius &&
               direction == other.direction && cutoff == other.cutoff &&
               std::ranges::equal(polygon, other.polygon);
    }

    bool contains(Point2D p) const {
        if (polygon.empty())
            return false;
        bool inside = false;
        auto previous = polygon.back();
        for (auto v : polygon) {
            if ((v.y > p.y) != (previous.y > p.y) &&
                p.x < v.x + (previous.x - v.x) * (p.y - v.y) / (previous.y - v.y))
                inside = !inside;
            previous = v;
        }
        return inside;
    }

    float sample(Point2D p, const HeightField2D& field) const {
        auto delta = p - position;
        if (!polygon.empty())
            return contains(delta) ? intensity : 0;
        if (delta.dot(delta) >= radius * radius || radius <= 0)
            return 0;
        float distance = delta.length();
        float gain = 1;
        if (cutoff > -1 && distance > .0001f) {
            float cosine = delta.dot(direction) / distance;
            if (cosine <= cutoff || field.occluded(position, p))
                return 0;
            gain = std::min(1.f, (cosine - cutoff) / std::max(.001f, 1 - cutoff) * 3);
        }
        float falloff = std::clamp((radius - distance) / std::max(.001f, radius - inner), 0.f, 1.f);
        return intensity * falloff * falloff * gain;
    }
};

inline float flickerNoise(float time, float mix) {
    auto noise = [](float t) {
        auto hash = [](unsigned n) {
            n ^= n >> 16;
            n *= 0x7feb352du;
            n ^= n >> 15;
            return float(n & 65535) / 32767.5f - 1;
        };
        unsigned n = unsigned(std::floor(t));
        float u = t - n;
        return std::lerp(hash(n), hash(n + 1), u * u * (3 - 2 * u));
    };
    float t = std::abs(time);
    return std::lerp(noise(t), noise(t * 2.7f + 19), std::clamp(mix, 0.f, 1.f) * .5f);
}

class LightField2D {
    std::vector<std::uint8_t> rgba_;
    unsigned revision_{}, width_{}, height_{};
    CameraProjection2D camera_{};
    Vec3 ambient_{};
    float dither_{};
    int terrainX_{}, terrainY_{}, terrainWidth_{}, terrainHeight_{};
    std::vector<unsigned short> tiles_;
    std::vector<LightSource2D> lights_;
    std::vector<std::vector<Point2D>> shapes_;

    bool unchanged(unsigned width, unsigned height, const CameraProjection2D& camera, Vec3 ambient,
                   std::span<const LightSource2D> lights, const HeightField2D& terrain, float dither) const {
        return width_ == width && height_ == height && camera_.centre == camera.centre &&
               camera_.halfWidth == camera.halfWidth && camera_.halfHeight == camera.halfHeight &&
               ambient_.x == ambient.x && ambient_.y == ambient.y && ambient_.z == ambient.z &&
               dither_ == dither && terrainX_ == terrain.x && terrainY_ == terrain.y &&
               terrainWidth_ == terrain.width && terrainHeight_ == terrain.height &&
               std::ranges::equal(lights_, lights, &LightSource2D::same) &&
               std::ranges::equal(tiles_, terrain.tiles);
    }

    TexturePage page() const { return {nullptr, width_, height_, revision_, rgba_.data()}; }

  public:
    LightField2D() = default;
    LightField2D(const LightField2D&) = delete;
    LightField2D& operator=(const LightField2D&) = delete;
    unsigned colorAt(Point2D p) const {
        if (!width_ || !height_ || camera_.halfWidth <= 0 || camera_.halfHeight <= 0)
            return 0xffffff;
        auto uv = camera_.project(p, 0, 0, float(width_), float(height_));
        int x = int(std::clamp(uv.x, 0.f, float(width_ - 1)));
        int y = int(std::clamp(uv.y, 0.f, float(height_ - 1)));
        size_t i = (y * width_ + x) * 4;
        return unsigned(rgba_[i]) << 16 | unsigned(rgba_[i + 1]) << 8 | rgba_[i + 2];
    }
    TexturePage render(unsigned width, unsigned height, const CameraProjection2D& camera, Vec3 ambient,
                       std::span<const LightSource2D> lights, const HeightField2D& terrain = {},
                       float dither = .375f) {
        if (!width || !height)
            return {};
        float scale = std::min(1.f, 256.f / std::max(width, height));
        width = std::max(1u, unsigned(width * scale));
        height = std::max(1u, unsigned(height * scale));
        if (unchanged(width, height, camera, ambient, lights, terrain, dither))
            return page();
        width_ = width;
        height_ = height;
        camera_ = camera;
        ambient_ = ambient;
        dither_ = dither;
        terrainX_ = terrain.x;
        terrainY_ = terrain.y;
        terrainWidth_ = terrain.width;
        terrainHeight_ = terrain.height;
        tiles_.assign(terrain.tiles.begin(), terrain.tiles.end());
        lights_.assign(lights.begin(), lights.end());
        shapes_.resize(lights.size());
        for (size_t i = 0; i < lights.size(); ++i) {
            auto shape = lights[i].polygon;
            shapes_[i].assign(shape.begin(), shape.end());
            lights_[i].polygon = shapes_[i];
        }
        rgba_.resize(width * height * 4);
        constexpr unsigned pattern[]{0, 8, 2, 10, 12, 4, 14, 6, 3, 11, 1, 9, 15, 7, 13, 5};
        for (unsigned y = 0; y < height; ++y) {
            float py = camera.centre.y + camera.halfHeight * (1 - (2 * y + 1.f) / height);
            for (unsigned x = 0; x < width; ++x) {
                Point2D p{camera.centre.x + camera.halfWidth * ((2 * x + 1.f) / width - 1), py};
                auto color = ambient;
                for (const auto& light : lights) {
                    float amount = light.sample(p, terrain);
                    color.x += light.r * amount;
                    color.y += light.g * amount;
                    color.z += light.b * amount;
                }
                auto i = (y * width + x) * 4;
                float bias = (float(pattern[(y % 4) * 4 + x % 4]) / 16 - .5f) * dither / 8;
                auto channel = [bias](float c) {
                    return std::uint8_t(255 * std::clamp(std::round((c + bias) * 8) * .125f, 0.f, 1.f));
                };
                rgba_[i] = channel(color.x);
                rgba_[i + 1] = channel(color.y);
                rgba_[i + 2] = channel(color.z);
                rgba_[i + 3] = 255;
            }
        }
        if (!++revision_)
            ++revision_;
        return page();
    }
};
}
