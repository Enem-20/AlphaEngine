#pragma once

#if !ALPHA_PS1 && !ALPHA_MEGADRIVE && (ALPHA_EDITOR || ALPHA_SCENE_SPLIT_SCREEN)
#include <Alpha/Engine/CameraProjection2D.hpp>
#include <Alpha/Engine/GameFrame.hpp>
#include <Alpha/Engine/SplitScreen.hpp>
#include <algorithm>
#include <array>
#include <cmath>
#include <concepts>
#include <tuple>
#include <vector>

namespace Alpha::Engine::Game::scene_detail {
// Custom systems can submit screen-space commands beyond their view. Clip
// those commands only, keeping the existing frame and its texture pages.
class ViewClip {
    int left_, top_, right_, bottom_;
    struct Vertex { float x, y, u, v; };

    static unsigned cut(const Vertex* source, unsigned size, Vertex* out, float Vertex::*axis,
                        float edge, bool lower) {
        if (!size) return 0;
        auto inside = [&](const Vertex& v) { return lower ? v.*axis >= edge : v.*axis <= edge; };
        unsigned n{};
        auto a = source[size - 1];
        for (unsigned i = 0; i < size; ++i) {
            const auto b = source[i];
            if (inside(a) != inside(b)) {
                const float t = (edge - a.*axis) / (b.*axis - a.*axis);
                auto mix = [t](float x, float y) { return x + (y - x) * t; };
                out[n++] = {mix(a.x,b.x), mix(a.y,b.y), mix(a.u,b.u), mix(a.v,b.v)};
            }
            if (inside(b)) out[n++] = b;
            a = b;
        }
        return n;
    }

    // Each plane adds at most one vertex to the convex polygon. Split quads
    // into the same two triangles as the renderer before clipping.
    void triangle(const DrawCommand& cmd, Vertex first, Vertex second, Vertex third,
                  std::vector<DrawCommand>& out) const {
        Vertex a[7]{first, second, third}, b[7];
        auto n = cut(a, 3, b, &Vertex::x, float(left_), true);
        n = cut(b, n, a, &Vertex::x, float(right_), false);
        n = cut(a, n, b, &Vertex::y, float(top_), true);
        n = cut(b, n, a, &Vertex::y, float(bottom_), false);
        auto texel = [](float v) { return static_cast<unsigned char>(std::clamp(std::lround(v), 0l, 255l)); };
        for (unsigned i = 2; i < n; ++i) {
            auto& tri = out.emplace_back(cmd);
            tri.mapping.mapped = true;
            for (unsigned j = 0; j < 3; ++j) {
                const auto& p = a[j ? i + j - 2 : 0];
                tri.points[j] = {short(std::lround(p.x)), short(std::lround(p.y))};
                tri.mapping.corners[j] = {texel(p.u), texel(p.v)};
            }
            tri.points[3] = tri.points[2];
        }
    }

    void polygon(GameFrame& frame, DrawCommand cmd, std::vector<DrawCommand>& out) const {
        const bool mapped = cmd.mapping.mapped;
        if (!mapped && cmd.textured() && (cmd.u + cmd.w > 255 || cmd.v + cmd.h > 255)) {
            // Mapped texel coordinates are bytes even on large RGBA pages.
            const auto* page = frame.texture(cmd.surface.page);
            if (!page || !page->width || !page->height) return;
            auto style = cmd.surface.material ? *cmd.surface.material : Material{};
            auto fit = [](float& origin, float& scale, auto& start, auto& extent, unsigned size) {
                origin += scale * start / size;
                start = 0;
                const unsigned encoded = std::min(255u, size);
                scale *= float(extent) / encoded;
                extent = static_cast<unsigned short>(encoded);
            };
            fit(style.offsetU, style.scaleU, cmd.u, cmd.w, page->width);
            fit(style.offsetV, style.scaleV, cmd.v, cmd.h, page->height);
            cmd.surface.material = frame.style(std::move(style));
        }
        Vertex a[4];
        const unsigned n = mapped ? 3 : 4;
        for (unsigned i = 0; i < n; ++i) {
            const auto point = cmd.points[i];
            const unsigned u = cmd.textured() ? cmd.u : 0, v = cmd.textured() ? cmd.v : 0;
            const unsigned w = cmd.textured() ? cmd.w : 255, h = cmd.textured() ? cmd.h : 255;
            a[i] = {float(point.x), float(point.y),
                    float(mapped ? cmd.mapping.corners[i].u : u + (i == 1 || i == 2 ? w : 0)),
                    float(mapped ? cmd.mapping.corners[i].v : v + (i >= 2 ? h : 0))};
        }
        triangle(cmd, a[0], a[1], a[2], out);
        if (!mapped) triangle(cmd, a[0], a[2], a[3], out);
    }

    // An atlas origin can exceed the range of DrawCommand::u/v after a
    // partial crop. Apply the crop to a frame-owned material instead.
    bool rectangle(GameFrame& frame, DrawCommand& cmd) const {
        auto& p = cmd.points;
        const int x = p[0].x, y = p[0].y, w = p[2].x - x, h = p[2].y - y;
        const int l = std::clamp(x, left_, right_), r = std::clamp(x + w, left_, right_);
        const int t = std::clamp(y, top_, bottom_), b = std::clamp(y + h, top_, bottom_);
        if (l == r || t == b) return false;
        if (cmd.textured() || cmd.surface.material) {
            auto style = cmd.surface.material ? *cmd.surface.material : Material{};
            const auto* page = cmd.textured() ? frame.texture(cmd.surface.page) : nullptr;
            if (cmd.textured() && (!page || !page->width || !page->height)) return false;
            auto crop = [](float& origin, float& scale, int offset, int extent, int size,
                           unsigned texel, unsigned span, unsigned pageSize) {
                const float fraction = float(extent) / size;
                origin += scale * (float(offset) / size * span + (1.f - fraction) * texel) / pageSize;
                scale *= fraction;
            };
            crop(style.offsetU, style.scaleU, l-x, r-l, w, page ? cmd.u : 0, page ? cmd.w : 1, page ? page->width : 1);
            crop(style.offsetV, style.scaleV, t-y, b-t, h, page ? cmd.v : 0, page ? cmd.h : 1, page ? page->height : 1);
            cmd.surface.material = frame.style(std::move(style));
        }
        p[0] = {short(l), short(t)};
        p[1] = {short(r), short(t)};
        p[2] = {short(r), short(b)};
        p[3] = {short(l), short(b)};
        return true;
    }

  public:
    explicit ViewClip(Levels::View v)
        : left_(v.x), top_(v.y), right_(v.x + int(v.width)), bottom_(v.y + int(v.height)) {}

    Status apply(GameFrame& frame, unsigned first) const {
        std::vector<DrawCommand> tail;
        frame.filterFrom(first, [&](DrawCommand& cmd) {
            const auto& p = cmd.points;
            // Already projected into one viewport. Native canvas layers are
            // instead distributed to both viewports by the renderer.
            if (cmd.layer == DrawCommand::Layer::Canvas || cmd.layer == DrawCommand::Layer::Projected)
                cmd.layer = DrawCommand::Layer::Default;
            if (cmd.layer != DrawCommand::Layer::Window && !std::ranges::all_of(p, [&](auto vertex) {
                return vertex.x >= left_ && vertex.x <= right_ && vertex.y >= top_ && vertex.y <= bottom_;
            })) {
                if (cmd.mapping.mapped || p[0].x != p[3].x || p[0].y != p[1].y ||
                    p[1].x != p[2].x || p[2].y != p[3].y) {
                    polygon(frame, cmd, tail);
                    return false;
                }
                if (!rectangle(frame, cmd)) return false;
            }
            // Stage only after a clipped polygon expands into several draws.
            if (tail.empty()) return true;
            tail.push_back(cmd);
            return false;
        });
        for (const auto& cmd : tail)
            if (!frame.submit(cmd)) return fail("Split view exceeds the draw command budget");
        return {};
    }
};

template<class Resource>
concept PlayerView = requires(Resource& resource) {
    { resource.view } -> std::same_as<CameraProjection2D&>;
    { resource.player } -> std::same_as<int&>;
};

// Adapt conventional camera and actor resources without depending on game
// component types. Explicit scene cameras take precedence over actor focus.
inline bool focusPlayer(auto& source, PlayerView auto& state) {
    if constexpr (requires {
        requires std::is_pointer_v<decltype(source.focus(state.player))>;
        { source.focus(state.player)->position() } -> std::convertible_to<Point2D>;
        { source.focus(state.player)->player == state.player } -> std::convertible_to<bool>;
    }) {
        auto* actor = source.focus(state.player);
        if (!actor || actor->player != state.player) return false;
        state.view.centre = actor->position();
        if constexpr (requires { state.view.halfHeightAt(actor->depth, state.cameraZ, state.fov); })
            state.view.halfHeight = state.view.halfHeightAt(actor->depth, state.cameraZ, state.fov);
        return true;
    }
    return false;
}

template<std::size_t Index = 0, class... Resources>
Status withViewResources(auto& runtime, auto& scenes, std::tuple<Resources...>& resources, auto& paint) {
    if constexpr (Index == sizeof...(Resources)) return paint();
    else if constexpr (!PlayerView<std::tuple_element_t<Index, std::tuple<Resources...>>>)
        return withViewResources<Index + 1>(runtime, scenes, resources, paint);
    else {
        auto& state = std::get<Index>(resources);
        const auto revision = scenes.revision();
        const auto view = state.view;
        const int player = std::exchange(state.player, scenes.viewPlayer);
        constexpr bool cameraIndex = requires { { state.camera } -> std::same_as<int&>; };
        int camera{};
        if constexpr (cameraIndex) camera = state.camera;
        if (scenes.viewCamera >= 0) {
            if constexpr (cameraIndex) state.camera = scenes.viewCamera;
            auto* eye = scenes.object(runtime, unsigned(scenes.viewCamera));
            if constexpr (requires { state.view.centre = state.position(*eye); })
                if (eye) state.view.centre = state.position(*eye);
        } else {
            std::apply([&](auto&... source) { (void)(focusPlayer(source, state) || ...); }, resources);
        }
        state.view.halfWidth = state.view.halfHeight * scenes.view.width / scenes.view.height;
        auto result = withViewResources<Index + 1>(runtime, scenes, resources, paint);
        if (scenes.revision() == revision) {
            state.view = view;
            state.player = player;
            if constexpr (cameraIndex) state.camera = camera;
        }
        return result;
    }
}

inline Status paintViews(auto& runtime, auto& scenes, SplitScreen split, auto& resources, auto paint) {
    if (!split.valid()) return fail("Invalid SplitScreen layout or player");
    const auto full = scenes.view;
    const auto views = split.views(full);
    for (const auto& v : views)
        if (!v.width || !v.height) return paint();
    const auto& level = scenes.currentLevel();
    const unsigned sources[]{split.firstCamera.id, split.secondCamera.id};
    std::array<int, 2> cameras{-1, -1};
    std::array<std::uint64_t, 2> ids{};
    for (unsigned i = 0; i < 2; ++i) {
        if (!sources[i]) continue;
        const auto slot = level.sourceSlot(sources[i]);
        auto* eye = slot < level.count ? scenes.object(runtime, slot) : nullptr;
        // A referenced camera may be streamed out, inactive or deleted in Play.
        // Keep its authored reference and use player focus until it returns.
        if (!eye || !eye->active()) continue;
        cameras[i] = int(slot);
        ids[i] = eye->id();
    }
    const auto revision = scenes.revision();
    auto& frame = runtime.draw();
    return frame.batch([&]() -> Status {
        frame.splitScreen(views, ids, unsigned(level.canvasWidth), unsigned(level.canvasHeight));
        for (unsigned i = 0; i < 2; ++i) {
            const auto first = frame.commandCount();
            scenes.view = views[i];
            scenes.viewPlayer = int(i ? split.secondPlayer : split.firstPlayer);
            scenes.viewCamera = cameras[i];
            auto result = withViewResources(runtime, scenes, resources, paint);
            scenes.viewPlayer = scenes.viewCamera = -1;
            scenes.view = full;
            if (!result) return result;
            if (auto s = ViewClip(views[i]).apply(frame, first); !s) return s;
            if (scenes.revision() != revision) return {};
        }
        const auto& a = views[0];
        const auto& b = views[1];
        const int x = a.x + int(a.width), y = a.y + int(a.height);
        if ((b.x > x && !frame.fill(x, a.y, b.x - x, int(a.height), 0)) ||
            (b.y > y && !frame.fill(a.x, y, int(a.width), b.y - y, 0)))
            return fail("Cannot draw the split-screen divider");
        return {};
    });
}
}
#endif
