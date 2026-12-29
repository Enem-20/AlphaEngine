#pragma once

#include <Alpha/Contracts/RenderFrame.hpp>
#if !ALPHA_PS1 || ALPHA_SCENE_INTERPOLATION
#include <Alpha/Engine/RenderInterpolation.hpp>
#endif
#include <type_traits>
#include <cstddef>
#if ALPHA_PS1
#include <Alpha/Engine/FixedMath.hpp>
#endif
#include <Alpha/Contracts/Result.hpp>

namespace Alpha::Engine {

class RenderInterpolation;
namespace detail {
inline const RenderInterpolation* frameInterpolation(const auto& output) {
#if !ALPHA_PS1 || ALPHA_SCENE_INTERPOLATION
    if constexpr (requires { output.interpolation(); }) return output.interpolation();
#endif
    return nullptr;
}
inline const Transform& displayPose(const RenderInterpolation* poses, const auto& object, const Transform& current) {
#if !ALPHA_PS1 || ALPHA_SCENE_INTERPOLATION
    if constexpr (requires { object.id(); })
        if (poses) return poses->pose(object.id(), current);
#endif
    return current;
}
}

#if ALPHA_PS1
namespace detail {
inline void copyCommand(DrawCommand& target, const DrawCommand& source) noexcept {
#if defined(__GNUC__)
    using Word [[gnu::may_alias]] = unsigned;
    static_assert(std::is_trivially_copyable_v<DrawCommand> && alignof(DrawCommand) >= alignof(Word));
    static_assert(sizeof(DrawCommand) % sizeof(Word) == 0);
    Word* dst = reinterpret_cast<Word*>(&target);
    const Word* src = reinterpret_cast<const Word*>(&source);
#pragma GCC unroll 16
    for (unsigned i = 0; i < sizeof(DrawCommand) / sizeof(Word); ++i) dst[i] = src[i];
#else
    target = source;
#endif
}
}
#endif

class FrameEncoder {
    friend class GameFrame;
    DrawCommand* commands_;
    unsigned capacity_, size_{};
    TexturePage atlas_{};
#if ALPHA_PS1
    int clipWidth_{}, clipHeight_{};
#endif

    static float scaled(float value, float scale) noexcept {
#if ALPHA_PS1
        if (std::bit_cast<unsigned>(scale) == 0x3f800000u) return value;
#endif
        return value * scale;
    }

    static float sine(float angle) noexcept {
        angle -= int(angle / 360) * 360;
        if (angle > 180) angle -= 360;
        if (angle < -180) angle += 360;
        float x = angle < 0 ? -angle : angle;
        float t = x * (180 - x);
        return (angle < 0 ? -4 : 4) * t / (40500 - t);
    }

    bool quad(float x, float y, float w, float h, float angle, unsigned rgb, Sprite area,
              DrawSurface surface = {}, const TexturePage* selected = nullptr) {
        const auto& page = selected ? *selected : atlas_;
#if ALPHA_PS1
        using namespace FixedMath;
        const auto magnitude = [](float f) { return std::bit_cast<unsigned>(f) & 0x7fffffffu; };
        if (magnitude(x) > magnitude(32767.f) || magnitude(y) > magnitude(32767.f) ||
            std::bit_cast<unsigned>(w) - 1 >= magnitude(1023.f) ||
            std::bit_cast<unsigned>(h) - 1 >= magnitude(511.f) || magnitude(angle) > magnitude(1e7f))
            return false;
#else
        if (!(x >= -32767 && x <= 32767 && y >= -32767 && y <= 32767 &&
              w > 0 && h > 0 && w <= 1023 && h <= 511 && angle >= -1e7f && angle <= 1e7f))
            return false;
#endif
        if (area.w && (!page.valid() || !area.h || area.u + area.w > page.width ||
            area.v + area.h > page.height))
            return false;
#if ALPHA_PS1
        if (magnitude(x) > magnitude(2048.f) || magnitude(y) > magnitude(2048.f)) return true;
        const int px = fromFloat<8>(x), py = fromFloat<8>(y);
        const int dx = fromFloat<8>(w), dy = fromFloat<8>(h);
        if (clipWidth_) {
            const int extent = ((dx + dy) >> 1) + 256;
            if (px < -extent || py < -extent || px > clipWidth_ + extent || py > clipHeight_ + extent)
                return true;
        }
        const auto point = [](int x, int y) {
            return DrawCommand::Point{short((x + 128 - (x < 0)) >> 8), short((y + 128 - (y < 0)) >> 8)};
        };
        if (!magnitude(angle)) {
            const int hx = dx >> 1, hy = dy >> 1;
            return submitScreenQuad(point(px - hx, py - hy), point(px + hx, py + hy), rgb, area, surface);
        }
        const unsigned phase = phaseFromDegrees(angle);
        const int s = sin12(phase), c = cos12(phase);
        const int u = (c * dx) >> 13, v = (s * dx) >> 13;
        const int a = (-s * dy) >> 13, b = (c * dy) >> 13;
        return submit({{point(px-u-a,py-v-b), point(px+u-a,py+v-b), point(px+u+a,py+v+b), point(px-u+a,py-v+b)},
                       rgb, area.u, area.v, area.w, area.h, surface});
#else
        const auto s = angle ? sine(angle) : 0.f;
        const auto c = angle ? sine(angle + 90) : 1.f;
        const auto dx = w * .5f, dy = h * .5f;
        const auto u = c * dx, v = s * dx, a = -s * dy, b = c * dy;
        const auto point = [](float px, float py) {
            return DrawCommand::Point{short(px < 0 ? px - .5f : px + .5f), short(py < 0 ? py - .5f : py + .5f)};
        };
        if (x < -2048 || x > 2048 || y < -2048 || y > 2048) return true;
        return submit({{point(x-u-a,y-v-b), point(x+u-a,y+v-b), point(x+u+a,y+v+b), point(x-u+a,y-v+b)},
                       rgb, area.u, area.v, area.w, area.h, surface});
#endif
    }

public:
    template<class Output>
    static Status paint(Output& output, const Transform& transform, const Rectangle* rectangle, const Sprite* sprite) {
        if ((rectangle && !output.draw(transform, *rectangle)) || (sprite && !output.draw(transform, *sprite)))
            return fail("Invalid geometry, sprite or full render queue");
        return {};
    }

    template<class Scene, class Output, class Painter, class Cached = std::nullptr_t>
    static Status encode(Scene& scene, Output& output, Painter&& painter, Cached cached = nullptr) {
        return output.batch([&]() -> Status {
            Status status;
            scene.eachObject([&](auto& object) {
                if (!status || !object.active()) return;
                const auto* transform = object.template getComponent<Transform>();
                if (!transform) return;
                transform = &detail::displayPose(detail::frameInterpolation(output), object, *transform);
                if constexpr (requires(const Rectangle*& r) { cached(object, r); }) {
                    const Rectangle* hit = nullptr;
                    if (cached(object, hit)) {
                        if (hit) status = paint(output, *transform, hit, nullptr);
                        return;
                    }
                } else if constexpr (!std::is_same_v<Cached, std::nullptr_t>) {
                    if (const auto* rectangle = cached(object)) {
                        status = paint(output, *transform, rectangle, nullptr);
                        return;
                    }
                }
                const Rectangle* rectangle = nullptr;
                const Sprite* sprite = nullptr;
                if constexpr (Scene::template hasComponentType<Rectangle>)
                    rectangle = object.template getComponent<Rectangle>();
                if constexpr (Scene::template hasComponentType<Sprite>)
                    sprite = object.template getComponent<Sprite>();
                status = painter(object, *transform, rectangle, sprite);
            });
            return status;
        });
    }

    template<class Scene, class Output>
    static Status encode(Scene& scene, Output& output) {
        return encode(scene, output, [&](auto&, const Transform& t, const Rectangle* r, const Sprite* s) {
            return paint(output, t, r, s);
        });
    }

    FrameEncoder(DrawCommand* storage, unsigned capacity) noexcept : commands_(storage), capacity_(capacity) {}
    void begin(TexturePage atlas = {}) noexcept { size_ = 0; atlas_ = atlas; }
    RenderFrame frame(std::uint32_t window = 0) const noexcept { return {atlas_, commands_, size_, window}; }
    template<class Emit> [[nodiscard]] Status batch(Emit&& emit) {
        const auto start = size_;
        auto status = emit();
        if (!status) size_ = start;
        return status;
    }
    [[nodiscard]] bool submit(const DrawCommand& draw) {
        if (!commands_ || size_ >= capacity_) return false;
#if ALPHA_PS1
        detail::copyCommand(commands_[size_++], draw);
#else
        commands_[size_++] = draw;
#endif
        return true;
    }
    [[nodiscard]] bool submitScreenQuad(DrawCommand::Point first, DrawCommand::Point opposite,
                                        unsigned rgb, Sprite uv, DrawSurface surface) {
        if (!commands_ || size_ >= capacity_) return false;
        auto& command = commands_[size_++];
        command.points[0] = first;
        command.points[1] = {opposite.x, first.y};
        command.points[2] = opposite;
        command.points[3] = {first.x, opposite.y};
        command.color = rgb;
        command.u = uv.u;
        command.v = uv.v;
        command.w = uv.w;
        command.h = uv.h;
        command.surface = surface;
        command.mapping = {};
#if !ALPHA_PS1 || ALPHA_SCENE_MIXED
        command.layer = DrawCommand::Layer::Default;
#endif
        return true;
    }
    [[nodiscard]] bool fill(int x, int y, int w, int h, unsigned rgb, DrawSurface surface = {}) {
        if (x < -32767 || y < -32767 || x > 32767 || y > 32767 || w <= 0 || h <= 0 ||
            w > 32767 - x || h > 32767 - y) return false;
        return submitScreenQuad({short(x), short(y)}, {short(x + w), short(y + h)}, rgb, {}, surface);
    }
    [[nodiscard]] bool draw(const Transform& t, const Rectangle& r) {
        if (!r.a) return true;
        return quad(t.position.x, t.position.y, scaled(r.width, t.scale.x), scaled(r.height, t.scale.y),
                    t.rotation.z, (r.r << 16) | (r.g << 8) | r.b, {});
    }
    [[nodiscard]] bool draw(const Transform& t, const Sprite& s) {
        return s.w && s.h && quad(t.position.x, t.position.y, s.w * s.scale * t.scale.x,
                                  s.h * s.scale * t.scale.y, t.rotation.z, s.tint, s);
    }
    template<class Scene> [[nodiscard]] Status process(Scene& scene) {
        return encode(scene, *this);
    }
};
}
