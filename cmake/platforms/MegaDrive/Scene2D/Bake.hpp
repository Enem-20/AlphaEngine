#pragma once
#include "Scene.hpp"

namespace Scene2D {
struct Point { double x, y; };
struct Obstacle { Point center; double width, height; bool capsule; };
struct Layer {
    const Object& object;
    double order{}, dx{}, dy{}, dw{}, dh{};
    bool actor{};
    double anchorX{}, anchorY{};
};
struct Actor {
    unsigned id;
    int x, y, anchorX, anchorY;
    unsigned first, frames;
};
struct Bake {
    std::vector<Layer> layers;
    std::vector<Obstacle> obstacles;
    std::vector<Point> boundary;
    std::vector<Image> sprites;
    std::vector<Actor> actors;
    Image canvas{320, 224};
    double radius{};
    unsigned palettes{2}, tileLimit{1536};

    void compose(const Scene& scene, Assets& assets) {
        require(!layers.empty(), "No visible 2D layers selected");
        // Sort pointers so adapters can refer to immutable source objects.
        std::vector<const Layer*> sorted;
        for (const auto& layer : layers) {
            require(std::isfinite(layer.order), "Invalid layer order");
            sorted.push_back(&layer);
        }
        std::stable_sort(sorted.begin(), sorted.end(), [](auto a, auto b) { return a->order < b->order; });
        for (const Layer* layer : sorted) {
            const auto& o = layer->object;
            require(text(o.data, "role", "Rectangle") == "Rectangle" && !get(o.data, "rx") &&
                    !get(o.data, "ry") && !get(o.data, "rz"), "Expected an axis-aligned Rectangle: " + text(o.data, "name"));
            const auto& material = assets.material(text(o.data, "material"));
            auto color = tint(text(o.data, "color", "#ffffff"));
            auto channel = [&](unsigned byte, const char* key) {
                double factor = get(material, key, 1);
                require(factor >= 0 && factor <= 1, "Invalid material tint");
                return static_cast<unsigned char>(std::round(factor * byte));
            };
            color = {channel(color.r,"r"), channel(color.g,"g"), channel(color.b,"b"), channel(255,"a")};
            if (!color.a) continue;
            const auto& image = assets.texture(material);
            const auto u = get(material, "scaleU", 1);
            require(u > 0 && u <= 1 && get(material, "scaleV", 1) == 1, "Expected horizontal atlas");
            int frames = pixel(1 / u);
            require(std::abs(frames * u - 1) < .00001, "Invalid scaleU in material");
            int w = pixel(o.width + layer->dw), h = pixel(o.height + layer->dh);
            int x = pixel(o.x + layer->dx + scene.offsetX), y = pixel(o.y + layer->dy + scene.offsetY);
            if (!layer->actor) {
                draw(canvas, image, x - w/2, y - h/2, w, h, color, 0, frames);
                continue;
            }
            require(w > 0 && w <= 16 && h > 0 && h <= 32 && sprites.size() + frames <= 191,
                    "Actor or frame count exceeds the 16x32 sprite/VRAM budget");
            int ax = pixel(layer->anchorX), ay = pixel(layer->anchorY);
            actors.push_back({o.id, x + ax, y + ay, 8 + ax, 16 + ay, unsigned(sprites.size()), unsigned(frames)});
            for (int i = 0; i < frames; ++i)
                draw(sprites.emplace_back(16,32), image, 8-w/2, 16-h/2, w,h,color,i,frames);
        }
    }

    // Rasterize the configuration space of a circular actor once on the host.
    // The console only needs a read-only bit per screen pixel.
    bool blocked(Point p) const {
        auto sq = [](double v) { return v*v; };
        if (!boundary.empty()) {
            bool inside{};
            Point a = boundary.back();
            for (Point b : boundary) {
                double dx = b.x-a.x, dy = b.y-a.y;
                double len2 = sq(dx) + sq(dy);
                if (len2 > 0) {
                    double t = std::clamp(((p.x-a.x)*dx + (p.y-a.y)*dy) / len2, 0., 1.);
                    if (sq(a.x+t*dx-p.x) + sq(a.y+t*dy-p.y) < sq(radius)) return true;
                }
                if ((a.y>p.y) != (b.y>p.y) && p.x < a.x + (p.y-a.y)*dx/dy) inside = !inside;
                a = b;
            }
            if (!inside) return true;
        }
        for (const auto& o : obstacles) {
            double round = o.capsule ? .5 * std::min(o.width,o.height) : 0;
            double dx = std::abs(p.x-o.center.x) - o.width*.5 + round;
            double dy = std::abs(p.y-o.center.y) - o.height*.5 + round;
            if (sq(std::max(0.,dx)) + sq(std::max(0.,dy)) <= sq(radius + round)) return true;
        }
        return false;
    }

    std::vector<unsigned char> collision(const Scene& scene) const {
        if (boundary.empty() && obstacles.empty()) return {};
        require(radius >= 0 && radius <= 320 && (boundary.empty() || boundary.size() >= 3),
                "Invalid actor radius or boundary");
        for (const auto& o : obstacles)
            require(o.width > 0 && o.height > 0, "Invalid obstacle size");
        std::vector<unsigned char> bits(224 * 40);
        for (int y = 0; y < 224; ++y)
            for (int x = 0; x < 320; ++x)
                if (blocked({double(x-scene.offsetX), double(y-scene.offsetY)}))
                    bits[y * 40 + x/8] |= 1u << (x & 7);
        return bits;
    }
};
}
