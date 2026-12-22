#pragma once

#include <Alpha/Engine/FixedUI.hpp>
#include <Alpha/Engine/GameScene.hpp>
#include <Alpha/Engine/GameLimits.hpp>
#include <Alpha/Engine/GameFrame.hpp>
#if ALPHA_PACKED_GAME
#include <Alpha/Engine/GameInput.hpp>
#include <Alpha/Engine/GameMaterials.hpp>
#endif

namespace Alpha::Engine::UI {

using Label = FixedText;
using Icon = FixedImage;

#if !ALPHA_PS1
struct PanelPainter {
    GameFrame& frame;
    int x{}, y{};
    const Brush* last{};
    const Material* style{};

    bool operator()(int left, int top, int w, int h, unsigned rgb) const {
        return frame.fill(x+left, y+top, w, h, rgb);
    }

    bool paint(const Brush& brush, Pixels area, Pixels crop, unsigned rgba) {
        if (crop.empty()) return true;
        const bool full = area.x == crop.x && area.y == crop.y &&
                          area.width == crop.width && area.height == crop.height && (rgba & 255) == 255;
        if (!full || last != &brush) {
            Material m;
            m.source = brush.material;
            if (!full) {
                m.a = float(rgba & 255) / 255;
                m.offsetU = float(crop.x - area.x) / area.width;
                m.offsetV = float(crop.y - area.y) / area.height;
                m.scaleU = float(crop.width) / area.width;
                m.scaleV = float(crop.height) / area.height;
            }
            style = frame.style(static_cast<Material&&>(m));
            last = full ? &brush : nullptr;
        }
        return frame.fill(x+crop.x, y+crop.y, crop.width, crop.height, rgba >> 8, {.material=style});
    }
};
#endif

class GameCanvas {
    using Page = SceneStorage<GameLimits::widgets, Canvas, RectTransform, Icon, Label, Button, ProgressBar, Slider, Brush>;
    Page page_;
    Pixels viewport_{};
    FixedUI<GameLimits::dynamic ? 0 : GameLimits::widgets> layout_;
public:
    using Object = Page::Object;
    static void eachType(auto&& visit) { Page::eachType(visit); }

    explicit GameCanvas(WindowId window = 1) : layout_(window) {}
    [[nodiscard]] Object* createObject() noexcept { return page_.createObject(); }
    [[nodiscard]] bool destroyObject(Object& object) noexcept { return page_.destroyObject(object); }
    Object* findObject(unsigned id) noexcept { return page_.findObject(id); }
    const Object* findObject(unsigned id) const noexcept { return page_.findObject(id); }
    void setViewport(Pixels bounds) noexcept { viewport_ = bounds; }
    Pixels viewport() const noexcept { return viewport_; }
    unsigned size() const noexcept { return page_.size(); }
    std::uint32_t focus() const noexcept { return layout_.focus(); }

    template<class Painter, class Texture = decltype(nullptr)>
    [[nodiscard]] Status frame(int width, int height, Navigation keys, Painter&& painter, Texture&& texture = nullptr) {
#if !ALPHA_PS1
        if constexpr (std::is_same_v<std::remove_cvref_t<Painter>, GameFrame>) {
            return painter.batch([&] {
                return layout_.frame(page_, width, height, keys, PanelPainter{painter}, texture);
            });
        } else
#endif
        if constexpr (requires { painter.fill(0, 0, 1, 1, 0u); }) {
            auto fill = [&](int x, int y, int w, int h, unsigned rgb) { return painter.fill(x, y, w, h, rgb); };
            auto draw = [&] { return layout_.frame(page_, width, height, keys, fill, texture); };
            if constexpr (requires { painter.batch(draw); }) return painter.batch(draw);
            else return draw();
        } else {
            return layout_.frame(page_, width, height, keys, painter, texture);
        }
    }
};

#if ALPHA_PACKED_GAME
class SceneUI {
    FixedUI<GameLimits::dynamic ? 0 : GameLimits::widgets, Image, Text> layout_;

    static bool image(const char* name, Pixels area, Pixels crop, unsigned color, GameFrame& frame, auto& resources) {
        return bool(GameMaterials::resolve(name, [&]<class T>(const char* path) -> Status {
            auto texture = resources.template load<T>(path);
            if (!texture) return fail(texture.error());
            const auto page = (*texture)->texture();
            auto slot = frame.bind(page);
            if (!slot) return fail(slot.error());
            auto region = [](unsigned extent, unsigned size, unsigned offset, unsigned span,
                             unsigned char& start, unsigned short& length) {
                const unsigned first = offset * size / extent;
                const unsigned last = ((offset + span) * size + extent - 1) / extent;
                start = static_cast<unsigned char>(first);
                length = static_cast<unsigned short>(last - first);
            };
            Sprite uv;
            region(area.width, page.width, crop.x - area.x, crop.width, uv.u, uv.w);
            region(area.height, page.height, crop.y - area.y, crop.height, uv.v, uv.h);
            const Transform transform{.position={crop.x + .5f * crop.width, crop.y + .5f * crop.height, 0}};
            if (!frame.drawQuad(transform, crop.width, crop.height, detail::modulate(color, (*texture)->tint()),
                                uv, {.page=*slot})) return fail("UI: invalid image dimensions");
            return {};
        }));
    }

public:
    [[nodiscard]] Status frame(auto& scene, unsigned width, unsigned height, GameInput keys,
                               GameFrame& frame, auto&& resources) {
        if constexpr (requires { scene.template has<RectTransform>(); }) {
            if (!scene.template has<RectTransform>() && !scene.template has<Canvas>()) return {};
        }
        const Navigation navigation{keys.down(GameButton::Up),
            keys.down(GameButton::Down) || keys.down(GameButton::Select),
            keys.down(GameButton::Left), keys.down(GameButton::Right),
            keys.down(GameButton::Cross) || keys.down(GameButton::Start),
            keys.held(GameButton::Cross) || keys.held(GameButton::Start)};
        auto fill = [&](int x, int y, int w, int h, unsigned rgb) { return frame.fill(x, y, w, h, rgb); };
        auto draw = [&](const char* path, Pixels area, Pixels crop, unsigned rgb) {
            return image(path, area, crop, rgb, frame, resources);
        };
        return frame.batch([&] { return layout_.frame(scene, width, height, navigation, fill, draw); });
    }
};
#endif

}
