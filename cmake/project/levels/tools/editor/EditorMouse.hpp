#pragma once

#include <SDL3/SDL.h>
#include <algorithm>
#include <cmath>
#include <mutex>
#include <utility>
#include <vector>
#include <string>

namespace Editor {
struct MouseFrame {
    float wheel{}, wheelX{}, wheelY{}, pressX{}, pressY{};
    int rows{}, columns{};
    float horizontal{};
    bool shift{};
    SDL_MouseButtonFlags pressed{}, held{};
    bool twice{}, alt{};
    std::vector<std::string> files;
};

class EditorMouse {
    std::mutex mutex_;
    MouseFrame pending_;
    SDL_WindowID source_{};
    float fraction_{}, horizontalFraction_{};
    bool watching_{};

    static bool SDLCALL capture(void* context, SDL_Event* event) {
        if (event->type != SDL_EVENT_MOUSE_WHEEL && event->type != SDL_EVENT_MOUSE_BUTTON_DOWN &&
            event->type != SDL_EVENT_DROP_FILE && event->type != SDL_EVENT_WINDOW_FOCUS_LOST)
            return true;
        auto& self = *static_cast<EditorMouse*>(context);
        std::lock_guard lock(self.mutex_);
        auto& frame = self.pending_;
        if (event->type == SDL_EVENT_DROP_FILE) {
            if(event->drop.data) frame.files.emplace_back(event->drop.data);
        } else if (event->type == SDL_EVENT_WINDOW_FOCUS_LOST) {
            frame = {};
        } else if (event->type == SDL_EVENT_MOUSE_WHEEL) {
            const auto& w = event->wheel;
            self.source_ = w.windowID;
            float step = w.y;
#if SDL_VERSION_ATLEAST(3, 2, 12)
            if (!step)
                step = float(w.integer_y);
#endif
            frame.wheel += w.direction == SDL_MOUSEWHEEL_FLIPPED ? -step : step;
            frame.horizontal += w.direction == SDL_MOUSEWHEEL_FLIPPED ? -w.x : w.x;
            frame.shift = SDL_GetModState() & SDL_KMOD_SHIFT;
            frame.wheelX = w.mouse_x;
            frame.wheelY = w.mouse_y;
        } else {
            const auto& b = event->button;
            self.source_ = b.windowID;
            if (b.button >= SDL_BUTTON_LEFT && b.button <= SDL_BUTTON_RIGHT) {
                frame.pressed |= SDL_BUTTON_MASK(b.button);
                frame.pressX = b.x;
                frame.pressY = b.y;
                frame.twice = b.button == SDL_BUTTON_LEFT && b.clicks == 2;
            }
        }
        return true;
    }

  public:
    EditorMouse() {
        if (SDL_WasInit(SDL_INIT_VIDEO))
            watching_ = SDL_AddEventWatch(capture, this);
    }
    ~EditorMouse() {
        if (watching_)
            SDL_RemoveEventWatch(capture, this);
    }
    MouseFrame read(int width, int height) {
        if (!watching_ && SDL_WasInit(SDL_INIT_VIDEO))
            watching_ = SDL_AddEventWatch(capture, this);
        if (!watching_)
            return {};
        SDL_PumpEvents();
        MouseFrame result;
        SDL_WindowID source;
        {
            std::lock_guard lock(mutex_);
            result = std::exchange(pending_, {});
            source = source_;
        }
        auto* window = SDL_GetMouseFocus();
        if (!window && source)
            window = SDL_GetWindowFromID(source);
        if (!window)
            window = SDL_GetKeyboardFocus();
        if (!window)
            return {};
        float x{}, y{};
        result.held = SDL_GetMouseState(&x, &y);
        result.alt = (SDL_GetModState() & SDL_KMOD_ALT) != 0;
        if (result.wheel || result.horizontal || result.pressed) {
            int w{}, h{};
            if (SDL_GetWindowSize(window, &w, &h) && w > 0 && h > 0) {
                if ((result.wheel || result.horizontal) && SDL_GetMouseFocus() == window) {
                    result.wheelX = x;
                    result.wheelY = y;
                }
                result.wheelX *= float(width) / w;
                result.wheelY *= float(height) / h;
                result.pressX *= float(width) / w;
                result.pressY *= float(height) / h;
            }
        }
        result.wheel = std::clamp(result.wheel, -20.f, 20.f);
        auto sideways = result.horizontal ? result.horizontal : result.shift ? -result.wheel : 0.f;
        horizontalFraction_ += std::clamp(sideways, -20.f, 20.f) * 5;
        result.columns = int(horizontalFraction_);
        horizontalFraction_ -= result.columns;
        fraction_ -= result.wheel * 3;
        result.rows = int(fraction_);
        fraction_ -= result.rows;
        return result;
    }
};
}
