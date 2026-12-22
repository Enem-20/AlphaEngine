#pragma once

#include <Alpha/Engine/Game.hpp>
#include <cmath>
#include <Alpha/Contracts/Rectangle.hpp>
#if ALPHA_PS1
#include <Alpha/Engine/GameMaterials.hpp>
#endif

namespace Gameplay::Layout {
struct SpriteCell {
    int x{}, y{}, w{}, h{};
    bool operator==(const SpriteCell &) const = default;
};

struct SpriteSettings {
    int pivotX{500}, pivotY{500}, left{}, top{}, right{}, bottom{}, fps{12}, loop{1};
    bool operator==(const SpriteSettings &) const = default;
    bool fits(SpriteCell cell) const { return left + right < cell.w && top + bottom < cell.h; }
    unsigned index(unsigned count, float seconds) const {
        unsigned n = unsigned(seconds * fps);
        return loop ? n % count : n < count ? n : count - 1;
    }
};

struct SpriteClip {
    const char *texture{};
    int width{}, height{};
    SpriteSettings settings{};
    const SpriteCell *frames{};
    unsigned count{};

    bool patches(unsigned index, float w, float h, auto &&emit) const {
        const auto &cell = frames[index];
        const auto &s = settings;
        w *= float(cell.w) / frames[0].w;
        h *= float(cell.h) / frames[0].h;
        float x = -w * (s.pivotX * .001f), y = -h * (s.pivotY * .001f);
        if (!(s.left | s.right | s.top | s.bottom)) return emit(x, y, x + w, y + h, cell);
        const float kx = w < s.left + s.right ? w / (s.left + s.right) : 1.f;
        const float ky = h < s.top + s.bottom ? h / (s.top + s.bottom) : 1.f;
        const float xs[]{x, x + s.left * kx, x + w - s.right * kx, x + w};
        const float ys[]{y, y + s.top * ky, y + h - s.bottom * ky, y + h};
        const int u[]{cell.x, cell.x + s.left, cell.x + cell.w - s.right, cell.x + cell.w};
        const int v[]{cell.y, cell.y + s.top, cell.y + cell.h - s.bottom, cell.y + cell.h};
        for (int j = 0; j < 3; ++j)
            for (int i = 0; i < 3; ++i) {
                if (xs[i + 1] <= xs[i] || ys[j + 1] <= ys[j] || u[i + 1] == u[i] || v[j + 1] == v[j]) continue;
                if (!emit(xs[i], ys[j], xs[i + 1], ys[j + 1],
                          SpriteCell{u[i], v[j], u[i + 1] - u[i], v[j + 1] - v[j]}))
                    return false;
            }
        return true;
    }

    Alpha::Engine::Status paint(Alpha::Engine::Runtime &runtime, float seconds,
                                const Alpha::Engine::Transform &pose, const Alpha::Engine::Rectangle &rect, int x,
                                int y, float scale) const {
        using namespace Alpha::Engine;
        auto &frame = runtime.draw();
        unsigned short page = 0;
#if ALPHA_PS1
        auto status = GameMaterials::resolve(texture, [&]<class T>(const char *path) -> Status {
            auto asset = runtime.resources().template load<T>(path);
            if (!asset) return fail(asset.error());
            auto tex = (*asset)->texture();
            if (tex.width != unsigned(width) || tex.height != unsigned(height))
                return fail("Sprite texture size changed");
            auto id = frame.bind(tex);
            if (!id) return fail(id.error());
            page = *id;
            return {};
        });
        if (!status) return status;
#endif
        unsigned color = (rect.r << 16) | (rect.g << 8) | rect.b;
        if (!draw(frame, settings.index(count, seconds), x + pose.position.x * scale, y + pose.position.y * scale,
                  rect.width * pose.scale.x, rect.height * pose.scale.y, scale, pose.rotation.z, color, page))
            return fail("Sprite draw budget exceeded");
        return {};
    }

    bool draw(Alpha::Engine::GameFrame &frame, unsigned index, float x, float y, float w, float h, float scale,
              float degrees, unsigned color, unsigned short page = 0,
              [[maybe_unused]] SpriteCell viewport = {}) const {
        using namespace Alpha::Engine;
        float angle = degrees * .01745329252f;
        float c = degrees ? std::cos(angle) : 1.f, s = degrees ? std::sin(angle) : 0.f;
        auto point = [&](float a, float b) {
            float px = x + (c * a - s * b) * scale, py = y + (s * a + c * b) * scale;
            auto pixel = [](float n) {
                return short(n < -32767 ? -32767 : n > 32767 ? 32767 : n < 0 ? n - .5f : n + .5f);
            };
            return DrawCommand::Point{pixel(px), pixel(py)};
        };
        return patches(index, w, h, [&](float l, float t, float r, float b, SpriteCell uv) {
            DrawCommand cmd{{point(l, t), point(r, t), point(r, b), point(l, b)}, color, 0, 0, 0, 0, {}};
#if ALPHA_PS1
            cmd.surface.page = page;
            cmd.u = uv.x;
            cmd.v = uv.y;
            cmd.w = uv.w;
            cmd.h = uv.h;
#else
            (void)page;
            Material m;
            m.texture = texture;
            m.blend = "alpha";
            m.filter = "nearest";
            m.offsetU = float(uv.x)/width;
            m.offsetV = float(uv.y)/height;
            m.scaleU = float(uv.w)/width;
            m.scaleV = float(uv.h)/height;
            if (!degrees && viewport.w>0 && viewport.h>0) {
                auto crop = [](int a,int b,int first,int size,float& offset,float& extent) {
                    int lo = a<first ? first : a, hi = b>first+size ? first+size : b;
                    if (hi<=lo) return false;
                    offset += extent*(lo-a)/(b-a);
                    extent *= float(hi-lo)/(b-a);
                    return true;
                };
                auto a = cmd.points[0], b = cmd.points[2];
                if (!crop(a.x,b.x,viewport.x,viewport.w,m.offsetU,m.scaleU) ||
                    !crop(a.y,b.y,viewport.y,viewport.h,m.offsetV,m.scaleV)) return true;
                for (auto& p : cmd.points) {
                    p.x = std::clamp(int(p.x),viewport.x,viewport.x+viewport.w);
                    p.y = std::clamp(int(p.y),viewport.y,viewport.y+viewport.h);
                }
            }
            cmd.surface.material = frame.style(std::move(m));
#endif
            return frame.submit(cmd);
        });
    }
};
}
