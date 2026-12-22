#pragma once

#include <Alpha/Engine/GameInput.hpp>
#include <Alpha/Engine/Point2D.hpp>
#include <SDL3/SDL_events.h>
#include <SDL3/SDL_gamepad.h>
#include <SDL3/SDL_init.h>
#include <SDL3/SDL_joystick.h>
#include <algorithm>
#include <atomic>
#include <chrono>

namespace Alpha::Engine {
class Gamepad {
    using Clock = std::chrono::steady_clock;
    SDL_Gamepad* pad_{};
    SDL_Joystick* joystick_{};
    Clock::time_point scan_{};
    unsigned port_{};
    std::atomic<bool> changed_{};
    bool initialized_{};
    unsigned short previous_{};

    static bool SDLCALL devicesChanged(void* context, SDL_Event* event) {
        if (event->type == SDL_EVENT_JOYSTICK_ADDED || event->type == SDL_EVENT_JOYSTICK_REMOVED)
            static_cast<Gamepad*>(context)->changed_.store(true, std::memory_order_relaxed);
        return true;
    }
    static SDL_JoystickID deviceFor(unsigned port) {
        int count{};
        auto* ids = SDL_GetJoysticks(&count);
        if (!ids) return 0;
        SDL_JoystickID id{};
        unsigned available = port;
        for (int i = 0; i < count; ++i) {
            int player = SDL_GetJoystickPlayerIndexForID(ids[i]);
            if (player < 0) continue;
            if (unsigned(player) == port) {
                id = ids[i];
                break;
            }
            if (unsigned(player) < port) --available;
        }
        for (int i = 0; !id && i < count; ++i) {
            if (SDL_GetJoystickPlayerIndexForID(ids[i]) >= 0) continue;
            if (!available) id = ids[i];
            else --available;
        }
        SDL_free(ids);
        return id;
    }
    void close() {
        if (pad_)
            SDL_CloseGamepad(pad_);
        if (joystick_)
            SDL_CloseJoystick(joystick_);
        pad_ = nullptr;
        joystick_ = nullptr;
        previous_ = 0;
    }
    void connect(unsigned port) {
        if (pad_ || joystick_) {
            int player = pad_ ? SDL_GetGamepadPlayerIndex(pad_) : SDL_GetJoystickPlayerIndex(joystick_);
            if (port_ == port && player >= 0 && unsigned(player) == port) return;
            close();
            scan_ = {};
        }
        auto now = Clock::now();
        if (port_ == port && now < scan_ && !changed_.load(std::memory_order_relaxed)) return;
        changed_.store(false, std::memory_order_relaxed);
        port_ = port;
        scan_ = now + std::chrono::seconds(1);
        if (!initialized_) {
            initialized_ = SDL_InitSubSystem(SDL_INIT_GAMEPAD);
            if (!initialized_) return;
            SDL_AddEventWatch(devicesChanged, this);
        }
        auto id = deviceFor(port);
        if (!id) return;
        if (SDL_IsGamepad(id)) pad_ = SDL_OpenGamepad(id);
        if (!pad_) joystick_ = SDL_OpenJoystick(id);
        auto* device = pad_ ? SDL_GetGamepadJoystick(pad_) : joystick_;
        if (!device) return;
        int player = SDL_GetJoystickPlayerIndex(device);
        if (player < 0) {
            if (!SDL_SetJoystickPlayerIndex(device, int(port))) close();
        } else if (unsigned(player) != port) close();
    }

    GameInput buttons() {
        GameInput result;
        const int count = joystick_ ? SDL_GetNumJoystickButtons(joystick_) : 0;
        const auto hat = joystick_ && SDL_GetNumJoystickHats(joystick_) > 0 ? SDL_GetJoystickHat(joystick_, 0) : 0;
        auto bind = [&](GameButton key, SDL_GamepadButton button, int index, unsigned mask = 0) {
            if (pad_ ? SDL_GetGamepadButton(pad_, button)
                     : (hat & mask) || (index < count && SDL_GetJoystickButton(joystick_, index)))
                result.buttons |= static_cast<unsigned short>(key);
        };
        bind(GameButton::Cross, SDL_GAMEPAD_BUTTON_SOUTH, 0);
        bind(GameButton::Circle, SDL_GAMEPAD_BUTTON_EAST, 1);
        bind(GameButton::Square, SDL_GAMEPAD_BUTTON_WEST, 2);
        bind(GameButton::Triangle, SDL_GAMEPAD_BUTTON_NORTH, 3);
        bind(GameButton::L1, SDL_GAMEPAD_BUTTON_LEFT_SHOULDER, 4);
        bind(GameButton::R1, SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER, 5);
        bind(GameButton::Select, SDL_GAMEPAD_BUTTON_BACK, 6);
        bind(GameButton::Start, SDL_GAMEPAD_BUTTON_START, 7);
        bind(GameButton::Up, SDL_GAMEPAD_BUTTON_DPAD_UP, 11, SDL_HAT_UP);
        bind(GameButton::Down, SDL_GAMEPAD_BUTTON_DPAD_DOWN, 12, SDL_HAT_DOWN);
        bind(GameButton::Left, SDL_GAMEPAD_BUTTON_DPAD_LEFT, 13, SDL_HAT_LEFT);
        bind(GameButton::Right, SDL_GAMEPAD_BUTTON_DPAD_RIGHT, 14, SDL_HAT_RIGHT);
        result.pressed = result.buttons & ~previous_;
        previous_ = result.buttons;
        return result;
    }

  public:
    Gamepad() = default;
    Gamepad(const Gamepad&) = delete;
    Gamepad& operator=(const Gamepad&) = delete;
    ~Gamepad() {
        if (initialized_) SDL_RemoveEventWatch(devicesChanged, this);
        close();
        if (initialized_)
            SDL_QuitSubSystem(SDL_INIT_GAMEPAD);
    }

    struct State {
        Point2D stick;
        bool northPressed{}, northDown{};
        Point2D aim;
        GameInput buttons;
    };

    State read(float deadZone = .125f) { return readPort(0, deadZone); }
    State readPort(unsigned port, float deadZone = .125f) {
        connect(port);
        if (!pad_ && !joystick_)
            return {};
        auto axis = [&](SDL_GamepadAxis key, int n) {
            return (pad_ ? SDL_GetGamepadAxis(pad_, key) : SDL_GetJoystickAxis(joystick_, n)) / 32768.f;
        };
        Point2D pos{axis(SDL_GAMEPAD_AXIS_LEFTX, 0), -axis(SDL_GAMEPAD_AXIS_LEFTY, 1)};
        auto keys = buttons();
        auto filter = [start = std::clamp(deadZone, 0.f, .99f)](Point2D value) {
            auto d = value.length();
            if (d <= start)
                return Point2D{};
            return value * (std::min(1.f, (d - start) / (1 - start)) / d);
        };
        Point2D aim{axis(SDL_GAMEPAD_AXIS_RIGHTX, 2), -axis(SDL_GAMEPAD_AXIS_RIGHTY, 3)};
        return {filter(pos), keys.down(GameButton::Triangle), keys.held(GameButton::Triangle), filter(aim), keys};
    }
};
}
