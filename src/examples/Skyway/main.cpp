#include "Course.hpp"
#include "DispatchHud.hpp"
#if SKYWAY_CAMPAIGN
#include "CampaignHud.hpp"
#include "CampaignWorld.hpp"
#endif
#include <Alpha/Engine/FrameClock.hpp>
#include <Alpha/Engine/Game.hpp>
#include <Alpha/Engine/Levels/Geometry.hpp>

#if SKYWAY_MEASURE
extern "C" void beginMeasure();
extern "C" void frameDone();
#endif

namespace Skyway {
using namespace Alpha::Engine;
class View {
    DrawCommand commands_[320];
    FrameEncoder frame_{commands_, 320};
    GameMeshRenderer meshes_;
    static float units(int n) { return n * (1.f / 64); }

    bool sky(const Course& game) {
        if (!frame_.fill(0, 0, 320, 240, 0x293d58) || !frame_.fill(0, 0, 320, 118, 0x6099b4) ||
            !frame_.fill(0, 67, 320, 50, 0x92babb) || !frame_.fill(0, 92, 320, 26, 0xe1be90) ||
            !frame_.fill(230, 48, 34, 38, 0xffe7a0) || !frame_.fill(226, 52, 42, 26, 0xffe7a0) ||
            !frame_.fill(224, 57, 46, 16, 0xffe7a0) || !frame_.fill(212, 73, 64, 2, 0x92babb) ||
            !frame_.fill(220, 79, 50, 3, 0x92babb))
            return false;
        for (int i = -1; i < 16; ++i) {
            const int h = 12 + ((unsigned(i + 1) * 71) % 47), x = i * 24 - game.camera / 12;
            if (!frame_.fill(x, 122 - h, 24, h, 0x496b83) || !frame_.fill(x + 3, 126 - h, 3, 5, 0xffd28e) ||
                !frame_.fill(x + 9, 126 - h, 3, 5, 0x89aebe))
                return false;
            const int top = 98 + (i + 1) * 17 % 39;
            if (!frame_.fill(i * 24 - game.camera / 6, top, 19, 240 - top, 0x304c68)) return false;
        }
        return true;
    }
    bool box(int x, int y, int z, int w, int h, int d, unsigned color) {
        const Transform pose{{units(x), units(y), units(z)}, {}, {units(w), units(h), units(d)}};
        return bool(Levels::solid(meshes_, pose, Levels::Role::Cube, color, false));
    }
    bool course(const Course& game, const Delivery& order) {
        const bool delivery = order.state != Delivery::State::Endless;
        // Keep the trailing edge of a gap visible until it passes the camera.
        const bool trailing = game.segment && Course::gap(game.segment - 1);
        for (unsigned i = 0; i < 5; ++i) {
            const unsigned section = game.segment + i;
            const int start = game.progress - int(i) * Course::length;
            const int end = start - Course::length + (Course::gap(section) ? 96 : 0);
            // Trim track behind the chase camera at the bottom of the viewport.
            const int front = i == 0 ? (trailing ? std::min(96, start) : 96) : start;
            if (front > end && !box(0, -20, (front + end) / 2, 340, 40, front - end, section % 2 ? 0x41878a : 0x367479))
                return false;
        }
        // The road is a single surface under the actors. Sorting its long
        // triangles against small obstacles by centroid would bury their feet.
        if (!meshes_.submit(frame_)) return false;
        if ((!Course::gap(game.segment) || game.progress < 288) && !box(game.x, 0, 0, 52, 2, 30, 0x24535d))
            return false;
        for (unsigned i = 0; i < 5; ++i) {
            const unsigned section = game.segment + i;
            const int start = game.progress - int(i) * Course::length;
            if (!Course::gap(section) && start < 300 &&
                !box(Course::lane(section), 29, start - 192, 58, 58, 58, 0xe37046))
                return false;
            // Trade distant lamps for the gate and HUD within the same PS1 command budget.
            if (delivery && i >= 2) continue;
            const int side = section % 2 ? 1 : -1;
            if (!box(side * 202, 8, start - 280, 32, 160, 32, 0x315274) ||
                !box(side * 202, 100, start - 280, 42, 24, 42, 0xffca66))
                return false;
            if (i < 3 && start < 260)
                for (int edge : {-1, 1})
                    if (!box(edge * 158, 0, start - 170, 12, 2, 110, 0x92dcd4)) return false;
        }
        if (delivery && order.state == Delivery::State::Running) {
            const int distance = order.remaining(game);
            if (distance <= 4 * Course::length) {
                const int x = Delivery::destination(order.delivered);
                constexpr int r = Delivery::gateRadius;
                for (int edge : {-1, 1})
                    if (!box(x + edge * r, 114, -distance, 10, 228, 14, 0x70f5db)) return false;
                if (!box(x, 232, -distance, 2 * r + 10, 12, 14, 0xffd46e)) return false;
            }
        }
        return true;
    }
    bool courier(const Course& game) {
        const int x = game.x, y = game.y;
        const int swing = game.y ? 10 : std::abs(int(game.tick % 32) - 16) - 8;
        for (int side : {-1, 1}) {
            const int stride = side * swing;
            if (!box(x + side * 10, y + 13 + std::max(0, stride), stride, 14, 26, 20, 0x203147) ||
                !box(x + side * 24, y + 42, -stride, 12, 25, 14, 0xf1944b))
                return false;
        }
        return box(x, y + 42, 0, 36, 36, 22, 0xf4bb53) && box(x, y + 75, 0, 40, 30, 30, 0xebeee5) &&
               box(x, y + 43, 14, 25, 24, 9, 0x923f47) && box(x, y + 48, 20, 15, 6, 4, 0xffe394);
    }

public:
#if SKYWAY_CAMPAIGN
    Status render(GameDevice& device, const Course& game, const Campaign& order, float dt) {
        frame_.begin(DispatchHud::atlas());
        meshes_.endFrame();
        if (!CampaignWorld::sky(frame_, game, order.route)) return fail("Sky command budget exceeded");
        const Transform eye{{units(game.camera), 2.35f, 4.75f}};
        if (auto s = meshes_.begin(320, 240, eye, {68}); !s) return s;
        const auto cube = [&](auto... args) { return box(args...); };
        if (!CampaignWorld::draw(frame_, meshes_, game, order.route, cube) || !courier(game))
            return fail("Campaign geometry budget exceeded");
        if (auto s = meshes_.submit(frame_); !s) return s;
        if (!CampaignHud(frame_).draw(game, order)) return fail("Campaign HUD full");
        return device.tick(dt, frame_.frame());
    }
#else
    Status render(GameDevice& device, const Course& game, const Delivery& order, float dt) {
        if constexpr (SKYWAY_REPLAY && !SKYWAY_DELIVERY) frame_.begin();
        else frame_.begin(DispatchHud::atlas());
        meshes_.endFrame();
        if (!sky(game)) return fail("Sky command budget exceeded");
        const Transform eye{{units(game.camera), 2.35f, 4.75f}};
        if (auto s = meshes_.begin(320, 240, eye, {68}); !s) return s;
        if (!course(game, order) || !courier(game)) return fail("Course geometry budget exceeded");
        if (auto s = meshes_.submit(frame_); !s) return s;
        if constexpr (!SKYWAY_REPLAY || SKYWAY_DELIVERY) {
            if (!DispatchHud(frame_).draw(game, order)) return fail("Delivery HUD full");
            if (order.state != Delivery::State::Endless) return device.tick(dt, frame_.frame());
        }
        if (!frame_.fill(12, 12, 100, 6, 0x1b3449) ||
            !frame_.fill(12, 12, 1 + game.progress / 4, 6, game.flash ? 0xfe7458 : 0xffdb88))
            return fail("HUD full");
        if (game.paused && (!frame_.fill(151, 32, 6, 16, 0xffffff) || !frame_.fill(163, 32, 6, 16, 0xffffff)))
            return fail("HUD full");
        for (int i = 0; i < int(game.score % 11); ++i)
            if (!frame_.fill(300 - i * 9, 12, 6, 6, 0xffdb88)) return fail("HUD full");
        return device.tick(dt, frame_.frame());
    }
#endif
};
} // namespace Skyway

int Alpha::Engine::runGame(GameDevice& device) {
    Skyway::View view;
    Skyway::Course game;
#if SKYWAY_CAMPAIGN
    Skyway::Campaign order;
#else
    Skyway::Delivery order;
    if constexpr (SKYWAY_DELIVERY) order.state = Skyway::Delivery::State::Ready;
#endif
    FrameClock clock;
    constexpr float step = 1.f / 60;
    float elapsed{};
    unsigned pressed{};
#if SKYWAY_MEASURE
    beginMeasure();
#endif
    while (!device.shouldQuit()) {
        const auto dt = clock.tick(SKYWAY_REPLAY);
        elapsed += dt;
        auto keys = device.input();
        pressed |= keys.pressed;
        while (elapsed >= step) {
            keys.pressed = static_cast<unsigned short>(pressed);
#if SKYWAY_CAMPAIGN
            if constexpr (SKYWAY_REPLAY) {
                order.step(game, order.replayInput(game));
                if (order.miss != Skyway::Campaign::Miss::None) return 2;
            } else order.step(game, keys);
#else
            if constexpr (SKYWAY_REPLAY && SKYWAY_DELIVERY) {
                order.step(game, order.replayInput(game));
                if (order.tries != Skyway::Delivery::maxTries) return 2;
            } else if constexpr (SKYWAY_REPLAY) game.step(keys, true);
            else order.step(game, keys);
#endif
            pressed = 0;
            elapsed -= step;
        }
        if (!view.render(device, game, order, dt)) return 1;
#if SKYWAY_MEASURE
        frameDone();
#endif
    }
    return 0;
}
