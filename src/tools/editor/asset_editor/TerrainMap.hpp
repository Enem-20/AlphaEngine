#pragma once

#include "StudioDocument.hpp"
#include <Alpha/Engine/Authoring/Terrain.hpp>
#include <memory>

namespace Editor {
struct TerrainBrush {
    Authoring::TerrainTool tool{};
    unsigned layer{};
    float radius{2}, strength{.4f}, target{};
};

// A single page for the whole map. It is regenerated on a stroke, never
// on camera motion. Retain submitted pages until the SDK releases them.
class TerrainMap {
    static constexpr int side = 256;
    struct Image {
        std::array<std::uint8_t, side * side * 4> rgba{};
        unsigned revision{};
        void render(const Authoring::Terrain& t) {
            const float step = float(t.cells) / side;
            for (int row = 0; row < side; ++row)
                for (int column = 0; column < side; ++column) {
                    const float x = (column + .5f) * step, z = (row + .5f) * step;
                    const auto& layer = t.layers[t.paint[unsigned(z) * t.cells + unsigned(x)]];
                    float h = t.height(x, z);
                    float slope =
                        (t.height(x + .5f, z) - t.height(x - .5f, z) + t.height(x, z + .5f) - t.height(x, z - .5f)) /
                        t.pitch;
                    float light = 1 + .32f * std::clamp(slope, -1.f, 1.f) + .25f * std::tanh(h * .15f);
                    if (std::fmod(x, float(t.tile)) < step || std::fmod(z, float(t.tile)) < step) light *= .78f;
                    const auto i = 4 * (row * side + column);
                    for (unsigned k = 0; k < 3; ++k)
                        rgba[i + k] =
                            std::uint8_t(std::clamp(float(layer.color >> (16 - 8 * k) & 255) * light, 0.f, 255.f));
                    rgba[i + 3] = 255;
                }
        }
    };
    std::shared_ptr<Image> image_;
    unsigned version_{};
    bool dirty_{true}, painting_{};
    float scale_{}, centerX_{}, centerZ_{}, lastX_{}, lastZ_{};
    Status picture(GameFrame& frame, Box box, int u, int v, int w, int h) const {
        return frame.batch([&]() -> Status {
            auto page = frame.bind({nullptr, side, side, image_->revision, image_->rgba.data()});
            if (!page) return fail(page.error());
            frame.retain(image_);
            const auto l = short(box.x), t = short(box.y), r = short(box.x + box.w), b = short(box.y + box.h);
            DrawCommand command{{{l, t}, {r, t}, {r, b}, {l, b}},
                                0xffffff,
                                std::uint8_t(u),
                                std::uint8_t(v),
                                std::uint16_t(w),
                                std::uint16_t(h),
                                {.page = *page}};
            if (!frame.submit(command)) return fail("Terrain preview exceeds the frame budget");
            return {};
        });
    }

  public:
    using Draft = StudioDocument<Authoring::Terrain>;
    void invalidate() {
        dirty_ = true;
        painting_ = false;
    }
    void fit() {
        scale_ = 0;
        painting_ = false;
    }
    bool stroke(Draft& doc, const TerrainBrush& brush, float x, float z, bool start) {
        if (start) {
            doc.checkpoint();
            lastX_ = x;
            lastZ_ = z;
            painting_ = true;
        }
        const float distance = std::hypot(x - lastX_, z - lastZ_);
        if (!start && distance < .25f) return false;
        const int n = std::max(1, int(std::ceil(distance / .5f)));
        bool changed = false;
        for (int i = 1; i <= n; ++i) {
            const auto f = float(i) / n;
            changed |= doc.value.brush(brush.tool, std::lerp(lastX_, x, f), std::lerp(lastZ_, z, f), brush.radius,
                                       brush.strength, brush.layer, brush.target);
        }
        lastX_ = x;
        lastZ_ = z;
        dirty_ |= changed;
        return changed;
    }
    bool draw(Surface& ui, GameFrame& frame, Box area, Draft& doc, const TerrainBrush& brush) {
        auto& t = doc.value;
        if (area.w < 1 || area.h < 1) return false;
        const float size = float(t.cells);
        if (!scale_) {
            scale_ = .91f * std::min(area.w, area.h) / size;
            centerX_ = centerZ_ = size * .5f;
        }
        float dx = ui.mouse.x - area.x - area.w * .5f, dz = ui.mouse.y - area.y - area.h * .5f;
        if (ui.hover(area)) {
            if (auto wheel = ui.zoomSteps(area)) {
                float start = 1 / scale_;
                scale_ = std::clamp(scale_ * std::pow(1.18f, std::clamp(wheel, -8.f, 8.f)), .1f, 48 * side / size);
                centerX_ += dx * (start - 1 / scale_);
                centerZ_ += dz * (start - 1 / scale_);
            }
            if (ui.gestures.held & MiddleButton) {
                centerX_ -= ui.gestures.relativeX / scale_;
                centerZ_ -= ui.gestures.relativeY / scale_;
                painting_ = false;
            }
        }
        centerX_ = std::clamp(centerX_, 0.f, size);
        centerZ_ = std::clamp(centerZ_, 0.f, size);
        const float px = scale_ * size / side;
        const float left = area.x + area.w * .5f - centerX_ * scale_, top = area.y + area.h * .5f - centerZ_ * scale_;
        auto screen = [](float v) { return int(std::round(v)); };
        const int x0 = std::max(area.x, screen(left)), y0 = std::max(area.y, screen(top)),
                  x1 = std::min(area.x + area.w, screen(left + size * scale_)),
                  y1 = std::min(area.y + area.h, screen(top + size * scale_));
        Box map{x0, y0, x1 - x0, y1 - y0};
        ui.fill({area.x, area.y, area.w, y0 - area.y}, Palette::inset);
        ui.fill({area.x, y1, area.w, area.y + area.h - y1}, Palette::inset);
        ui.fill({area.x, y0, x0 - area.x, map.h}, Palette::inset);
        ui.fill({x1, y0, area.x + area.w - x1, map.h}, Palette::inset);
        if (!(ui.gestures.held & LeftButton) || !ui.hover(map)) painting_ = false;
        bool changed = false;
        if (ui.hover(map)) {
            const float x = std::clamp(centerX_ + dx / scale_, 0.f, size),
                        z = std::clamp(centerZ_ + dz / scale_, 0.f, size);
            if (ui.gestures.held & RightButton) hovered = t.height(x, z);
            if (ui.mouse.pressed || painting_) changed = stroke(doc, brush, x, z, ui.mouse.pressed);
            for (int i = 0; i < 48; ++i) {
                float angle = i * 6.2831853f / 48;
                const int a = screen(ui.mouse.x + std::cos(angle) * scale_ * brush.radius);
                const int b = screen(ui.mouse.y + std::sin(angle) * scale_ * brush.radius);
                if (map.contains(a, b)) ui.rawFill({a - 1, b - 1, 3, 3}, 0xffffff);
            }
        }
        if (dirty_) {
            if (!image_ || !image_.unique()) image_ = std::make_shared<Image>();
            image_->render(t);
            image_->revision = ++version_;
            dirty_ = false;
        }
        int u = std::clamp(screen((x0 - left) / px), 0, side - 1), v = std::clamp(screen((y0 - top) / px), 0, side - 1);
        int w = std::clamp(screen((x1 - left) / px) - u, 1, side - u),
            h = std::clamp(screen((y1 - top) / px) - v, 1, side - v);
        if (auto s = picture(frame, map, u, v, w, h); !s) doc.error(s.error());
        return changed;
    }
    std::optional<float> hovered;
};
} // namespace Editor
