#pragma once

#include <Alpha/Engine/Export.hpp>
#include <Alpha/Engine/GameInput.hpp>
#include <Alpha/Engine/Point2D.hpp>
#include <atomic>
#include <chrono>

namespace Alpha::Engine {
class Gamepad {
    using Clock = std::chrono::steady_clock;
    void* pad_{};
    void* joystick_{};
    Clock::time_point scan_{};
    unsigned port_{};
    std::atomic<bool> changed_{};
    bool initialized_{};
    unsigned short previous_{};

    void close();
    void connect(unsigned port);

  public:
    Gamepad() = default;
    Gamepad(const Gamepad&) = delete;
    Gamepad& operator=(const Gamepad&) = delete;
    ALPHA_API ~Gamepad();

    struct State {
        Point2D stick;
        bool northPressed{}, northDown{};
        Point2D aim;
        GameInput buttons;
    };

    State read(float deadZone = .125f) { return readPort(0, deadZone); }
    ALPHA_API State readPort(unsigned port, float deadZone = .125f);
};
}
