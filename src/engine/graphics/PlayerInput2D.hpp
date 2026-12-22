#pragma once

#include <Alpha/Engine/Point2D.hpp>
#include <Alpha/Engine/GameInput.hpp>
#if ALPHA_GAMEPAD
#include <Alpha/Engine/Gamepad.hpp>
#endif

namespace Alpha::Engine {
struct MovementKeys {
    struct Key {
        int main, alternate;
        bool held(auto& window) const { return window.isKeyDown(main) || window.isKeyDown(alternate); }
    };
    Key left{4, 80}, right{7, 79}, up{26, 82}, down{22, 81};
};

struct Controls2D {
    Point2D direction{}, aim{};

    void keyboard(auto& window, const MovementKeys& keys = {}) {
        direction = {float(keys.right.held(window) - keys.left.held(window)),
                     float(keys.up.held(window) - keys.down.held(window))};
    }

    void applyPad(GameInput pad, Point2D stick = {}, Point2D look = {}) {
        Point2D arrows{float(pad.held(GameButton::Right) - pad.held(GameButton::Left)),
                       float(pad.held(GameButton::Up) - pad.held(GameButton::Down))};
        if (arrows != Point2D{}) stick = arrows;
        if (stick.dot(stick) > direction.dot(direction)) direction = stick;
        aim = look != Point2D{} ? look : arrows;
    }
};

struct PlayerInput2D {
#if ALPHA_GAMEPAD
    Alpha::Engine::Gamepad gamepad;
#endif
    template<class Commands = Controls2D>
    Commands read(auto& runtime, unsigned port = 0, Commands c = {}) {
#if ALPHA_PS1
        c.applyPad(runtime.input(port));
#else
        if constexpr (requires { c.keyboard(*runtime.windows().main()); }) {
            if (!port)
                if (auto w = runtime.windows().main()) c.keyboard(*w);
        }
#if ALPHA_GAMEPAD
        auto controller = gamepad.readPort(port);
        c.applyPad(controller.buttons, controller.stick, controller.aim);
#endif
#endif
        return c;
    }
};
}
