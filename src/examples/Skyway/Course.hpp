#pragma once
#include <Alpha/Engine/GameInput.hpp>
#include <algorithm>
#include <cmath>

namespace Skyway {
// Distances are in 1/64 units. Keep the camera and track close to the
// origin by advancing the segment index, even in an endless run.
struct Course {
    using Button = Alpha::Engine::GameButton;
    int x{}, camera{}, y{}, speedY{}, progress{}, flash{};
    unsigned score{};
    unsigned segment{}, tick{};
    bool paused{};
    static constexpr int length = 384, halfWidth = 170, stride = 6;
    static constexpr int lane(unsigned section) {
        constexpr int lanes[]{0, -96, 96, 0, 96, -96};
        return lanes[section % 6];
    }
    static constexpr bool gap(unsigned section) { return section % 3 == 2; }
#if SKYWAY_CAMPAIGN
    struct Rules { int wind{}; bool customContacts{}; };
    void step(Alpha::Engine::GameInput input, bool replay = false, Rules rules = {0, false}) {
#else
    void step(Alpha::Engine::GameInput input, bool replay = false) {
#endif
        if (input.down(Button::Start)) paused = !paused;
        if (paused) return;
        ++tick;
        if (flash) --flash;
        int steer = int(input.held(Button::Right)) - int(input.held(Button::Left));
        if (replay) steer = (tick / 24) % 2 ? -1 : 1;
#if SKYWAY_CAMPAIGN
        x = std::clamp(x + steer * 4 + rules.wind, -halfWidth + 16, halfWidth - 16);
#else
        x = std::clamp(x + steer * 4, -halfWidth + 16, halfWidth - 16);
#endif
        camera += (x - camera) / 6;
        const int obstacle = gap(segment) ? length - 48 : length / 2;
        if (!y && (replay ? progress == obstacle - 96 : input.down(Button::Cross))) speedY = 16;
        y = std::max(0, y + speedY);
        if (y)
            --speedY;
        else
            speedY = 0;
#if SKYWAY_CAMPAIGN
        if (!rules.customContacts)
#endif
        if (progress == obstacle) {
            if (gap(segment) ? y < 16 : (y < 58 && std::abs(x - lane(segment)) < 43)) {
                flash = 18;
                score = 0;
            } else
                ++score;
        }
        progress += stride;
        if (progress == length) {
            progress = 0;
            ++segment;
        }
    }
};
} // namespace Skyway
