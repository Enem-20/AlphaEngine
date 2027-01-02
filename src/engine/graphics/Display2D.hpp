#pragma once

namespace Alpha::Engine {
struct DisplaySize { unsigned width, height; };
constexpr DisplaySize displaySize(unsigned width, unsigned height) {
#if ALPHA_PS1
    return {320, 240};
#else
    return {width, height};
#endif
}
namespace UI {
struct WidgetArea {
    int x{}, y{}, w{}, h{};
#if ALPHA_PLAY_MODULE
    unsigned trace{};
#endif
    bool hit(float px, float py) const { return px >= x && px < x + w && py >= y && py < y + h; }
};

template<class Runtime, class Scene>
WidgetArea viewport(Runtime& runtime, const Scene& scene) {
#if ALPHA_EDITOR
    auto v = scene.view;
    return {v.x, v.y, int(v.width), int(v.height)};
#elif ALPHA_PS1
    constexpr auto size = displaySize(0, 0);
    return {0, 0, int(size.width), int(size.height)};
#else
#if !ALPHA_MEGADRIVE && ALPHA_SCENE_SPLIT_SCREEN
    if constexpr (requires { scene.viewPlayer; scene.view; }) {
        if (scene.viewPlayer >= 0) {
            const auto& v = scene.view;
            return {v.x, v.y, int(v.width), int(v.height)};
        }
    }
#endif
    if (auto w = runtime.windows().main()) {
        if (auto p = w->pointer(); p && p->drawableWidth > 0 && p->drawableHeight > 0)
            return {0, 0, p->drawableWidth, p->drawableHeight};
        return {0, 0, int(w->width().value_or(1280)), int(w->height().value_or(800))};
    }
    return {};
#endif
}
}
}
