#include <Alpha/Engine/Gamepad.hpp>
#include <SDL3/SDL_events.h>
#include <SDL3/SDL_gamepad.h>
#include <SDL3/SDL_init.h>
#include <SDL3/SDL_joystick.h>
#include <algorithm>

namespace Alpha::Engine {
namespace {
bool SDLCALL devicesChanged(void* context, SDL_Event* event) {
    if (event->type == SDL_EVENT_JOYSTICK_ADDED || event->type == SDL_EVENT_JOYSTICK_REMOVED)
        static_cast<std::atomic<bool>*>(context)->store(true, std::memory_order_relaxed);
    return true;
}

SDL_JoystickID deviceFor(unsigned port) {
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

GameInput buttons(SDL_Gamepad* pad, SDL_Joystick* joystick, unsigned short& previous) {
    GameInput result;
    const int count = joystick ? SDL_GetNumJoystickButtons(joystick) : 0;
    const auto hat = joystick && SDL_GetNumJoystickHats(joystick) > 0 ? SDL_GetJoystickHat(joystick, 0) : 0;
    auto bind = [&](GameButton key, SDL_GamepadButton button, int index, unsigned mask = 0) {
        if (pad ? SDL_GetGamepadButton(pad, button)
                 : (hat & mask) || (index < count && SDL_GetJoystickButton(joystick, index)))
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
    result.pressed = result.buttons & ~previous;
    previous = result.buttons;
    return result;
}
}

Gamepad::~Gamepad() {
    if (initialized_) SDL_RemoveEventWatch(devicesChanged, &changed_);
    close();
    if (initialized_)
        SDL_QuitSubSystem(SDL_INIT_GAMEPAD);
}

void Gamepad::close() {
    if (pad_)
        SDL_CloseGamepad(static_cast<SDL_Gamepad*>(pad_));
    if (joystick_)
        SDL_CloseJoystick(static_cast<SDL_Joystick*>(joystick_));
    pad_ = nullptr;
    joystick_ = nullptr;
    previous_ = 0;
}

void Gamepad::connect(unsigned port) {
    if (pad_ || joystick_) {
        int player = pad_ ? SDL_GetGamepadPlayerIndex(static_cast<SDL_Gamepad*>(pad_))
                          : SDL_GetJoystickPlayerIndex(static_cast<SDL_Joystick*>(joystick_));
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
        SDL_AddEventWatch(devicesChanged, &changed_);
    }
    auto id = deviceFor(port);
    if (!id) return;
    if (SDL_IsGamepad(id)) pad_ = SDL_OpenGamepad(id);
    if (!pad_) joystick_ = SDL_OpenJoystick(id);
    auto* device = pad_ ? SDL_GetGamepadJoystick(static_cast<SDL_Gamepad*>(pad_))
                        : static_cast<SDL_Joystick*>(joystick_);
    if (!device) return;
    int player = SDL_GetJoystickPlayerIndex(device);
    if (player < 0) {
        if (!SDL_SetJoystickPlayerIndex(device, int(port))) close();
    } else if (unsigned(player) != port) close();
}

Gamepad::State Gamepad::readPort(unsigned port, float deadZone) {
    connect(port);
    auto* pad = static_cast<SDL_Gamepad*>(pad_);
    auto* joystick = static_cast<SDL_Joystick*>(joystick_);
    if (!pad && !joystick)
        return {};
    auto axis = [&](SDL_GamepadAxis key, int n) {
        return (pad ? SDL_GetGamepadAxis(pad, key) : SDL_GetJoystickAxis(joystick, n)) / 32768.f;
    };
    Point2D pos{axis(SDL_GAMEPAD_AXIS_LEFTX, 0), -axis(SDL_GAMEPAD_AXIS_LEFTY, 1)};
    auto keys = buttons(pad, joystick, previous_);
    auto filter = [start = std::clamp(deadZone, 0.f, .99f)](Point2D value) {
        auto d = value.length();
        if (d <= start)
            return Point2D{};
        return value * (std::min(1.f, (d - start) / (1 - start)) / d);
    };
    Point2D aim{axis(SDL_GAMEPAD_AXIS_RIGHTX, 2), -axis(SDL_GAMEPAD_AXIS_RIGHTY, 3)};
    return {filter(pos), keys.down(GameButton::Triangle), keys.held(GameButton::Triangle), filter(aim), keys};
}
}
