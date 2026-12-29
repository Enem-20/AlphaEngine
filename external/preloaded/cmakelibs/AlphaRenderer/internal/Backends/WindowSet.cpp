#include "WindowSet.hpp"
#include <SDL3/SDL_clipboard.h>
#include <SDL3/SDL_events.h>
#include <SDL3/SDL_keyboard.h>
#include <SDL3/SDL_mouse.h>

namespace Alpha::Engine::Render {

static_assert(SDL_SCANCODE_COUNT <= detail::WindowInput::keyCount);

WindowSet::~WindowSet() {
    SDL_SetCursor(SDL_GetDefaultCursor());
    for (auto* cursor : cursors_)
        if (cursor) SDL_DestroyCursor(cursor);
}

void WindowSet::drain() {
    pending_.clear();
    const auto& service = *host_.windowService;
    service.drain(service.context, [](void* data, const detail::WindowEdit& source) noexcept {
        auto& pending = static_cast<WindowSet*>(data)->pending_;
        auto& item = pending.emplace_back(source, std::string{});
        using enum detail::WindowOp;
        if (source.op == Create || source.op == Title) item.title = source.title;
        if (source.op == Clipboard) item.text = source.text;
        item.edit.title = nullptr;
        item.edit.text = {};
    }, this);
}

void WindowSet::attach(const detail::WindowEdit& edit, SDL_Window* window) {
    views_.push_back({edit.id, window, edit.camera});
    const auto native = SDL_GetWindowID(window);
    auto& state = states_[native];
    state.id = edit.id;
    if (SDL_GetMouseFocus() == window) {
        auto& p = state.pointer;
        p.inside = true;
        p.down = (SDL_GetMouseState(&p.x, &p.y) & SDL_BUTTON_LMASK) != 0;
    }
    if (SDL_GetKeyboardFocus() == window) focused_ = native;
}

void WindowSet::report(WindowId id, const std::string& reason) const {
    const auto message = "Window " + std::to_string(id) + ": " + reason;
    host_.reportError(host_.context, message.c_str());
}

Status WindowSet::configure(WindowView& view, const Pending& command) {
    using enum detail::WindowOp;
    const auto& edit = command.edit;
    if (embedded_ && (edit.op == RelativeMouse || edit.op == Cursor || edit.op == TextInput ||
                      edit.op == Clipboard)) return {};
    if (edit.op == Clipboard && !SDL_SetClipboardText(command.text.c_str()))
        return fail(SDL_GetError());
    if (edit.op == TextInput) {
        const bool ok = edit.enabled ? SDL_StartTextInput(view.window) : SDL_StopTextInput(view.window);
        if (!ok) return fail(SDL_GetError());
    }
    if (edit.op == RelativeMouse && !SDL_SetWindowRelativeMouseMode(view.window, edit.enabled))
        return fail(SDL_GetError());
    if (edit.op == Cursor) {
        const auto index = static_cast<std::size_t>(edit.cursor);
        if (index >= cursors_.size()) return fail("Invalid cursor shape");
        if (!cursors_[index]) {
            constexpr SDL_SystemCursor shapes[]{
                SDL_SYSTEM_CURSOR_DEFAULT, SDL_SYSTEM_CURSOR_TEXT, SDL_SYSTEM_CURSOR_EW_RESIZE,
                SDL_SYSTEM_CURSOR_NS_RESIZE, SDL_SYSTEM_CURSOR_POINTER, SDL_SYSTEM_CURSOR_CROSSHAIR
            };
            cursors_[index] = SDL_CreateSystemCursor(shapes[index]);
            // Some window backends accept mouse input but have no system cursors.
            // The default cursor belongs to SDL and must stay out of our owning cache.
            if (!cursors_[index]) {
                SDL_ClearError();
                SDL_SetCursor(SDL_GetDefaultCursor());
                return {};
            }
        }
        SDL_SetCursor(cursors_[index]);
    }
    if (edit.op == Camera) view.camera = edit.camera;
    if (edit.op == Title || edit.op == Create) {
        if (command.title != SDL_GetWindowTitle(view.window) &&
            !SDL_SetWindowTitle(view.window, command.title.c_str())) return fail(SDL_GetError());
    }
    const bool fullscreen = (SDL_GetWindowFlags(view.window) & SDL_WINDOW_FULLSCREEN) != 0;
    if (edit.op == Size || edit.op == Create) {
        auto& state = states_[SDL_GetWindowID(view.window)];
        const int width = static_cast<int>(embedded_ ? std::min(edit.width, FrameOutput::maxWidth) : edit.width);
        const int height = static_cast<int>(embedded_ ? std::min(edit.height, FrameOutput::maxHeight) : edit.height);
        if (fullscreen) {
            state.restoreWidth = width;
            state.restoreHeight = height;
        } else {
            state.restoreWidth = 0;
            int w{}, h{};
            if (!SDL_GetWindowSize(view.window, &w, &h)) return fail(SDL_GetError());
            if ((width != w || height != h) && !SDL_SetWindowSize(view.window, width, height))
                return fail(SDL_GetError());
        }
    }
    if (edit.op == Presentation || edit.op == Create) {
        view.presentMode = edit.presentMode;
        if (!embedded_ && fullscreen != edit.fullscreen && !SDL_SetWindowFullscreen(view.window, edit.fullscreen))
            return fail(SDL_GetError());
    }
    return {};
}

bool WindowSet::pump() {
    for (auto& [_, state] : states_) {
        std::ranges::fill(state.keys.pressed, false);
        state.keys.events.clear();
        auto& p = state.pointer;
        p.pressed = p.released = p.pressInside = p.releaseInside = false;
        p.pressX = p.pressY = p.releaseX = p.releaseY = 0;
    }
    bool closed = false;
    SDL_Event event;
    while (SDL_PollEvent(&event)) {
        if (event.type == SDL_EVENT_QUIT) {
            quit_ = true;
        } else if (event.type == SDL_EVENT_WINDOW_CLOSE_REQUESTED) {
            auto it = states_.find(event.window.windowID);
            if (it == states_.end()) continue;
            const auto id = it->second.id;
            if (id == views_.front().id) quit_ = true;
            else if (auto window = host_.windows().get(id)) {
                (void)window->close();
                closed = true;
            }
        } else if (event.type == SDL_EVENT_WINDOW_FOCUS_GAINED || event.type == SDL_EVENT_WINDOW_FOCUS_LOST) {
            const auto native = event.window.windowID;
            auto it = states_.find(native);
            if (it == states_.end()) continue;
            if (event.type == SDL_EVENT_WINDOW_FOCUS_GAINED) {
                if (auto old = states_.find(focused_); old != states_.end() && old != it)
                    old->second.cancelInput();
                focused_ = native;
            } else {
                it->second.keys.events.push_back({.type = InputEventType::FocusLost});
                it->second.cancelInput();
                if (focused_ == native) focused_ = 0;
            }
        } else if (event.type == SDL_EVENT_WINDOW_MOUSE_ENTER || event.type == SDL_EVENT_WINDOW_MOUSE_LEAVE) {
            auto it = states_.find(event.window.windowID);
            if (it == states_.end()) continue;
            auto& p = it->second.pointer;
            p.inside = event.type == SDL_EVENT_WINDOW_MOUSE_ENTER;
            if (p.inside && SDL_GetWindowFromID(event.window.windowID) == SDL_GetMouseFocus())
                SDL_GetMouseState(&p.x, &p.y);
        } else if (event.type == SDL_EVENT_MOUSE_MOTION || event.type == SDL_EVENT_MOUSE_BUTTON_DOWN ||
                   event.type == SDL_EVENT_MOUSE_BUTTON_UP) {
            const bool motion = event.type == SDL_EVENT_MOUSE_MOTION;
            auto it = states_.find(motion ? event.motion.windowID : event.button.windowID);
            if (it == states_.end()) continue;
            auto& p = it->second.pointer;
            p.x = motion ? event.motion.x : event.button.x;
            p.y = motion ? event.motion.y : event.button.y;
            if (motion) {
                p.inside = true;
                it->second.keys.events.push_back({
                    .type = InputEventType::MouseMotion, .x = p.x, .y = p.y,
                    .deltaX = event.motion.xrel, .deltaY = event.motion.yrel
                });
            } else {
                const auto button = event.button.button;
                if (button < SDL_BUTTON_LEFT || button > SDL_BUTTON_RIGHT) continue;
                const auto mask = static_cast<std::uint8_t>(1u << (button - 1));
                const bool down = event.type == SDL_EVENT_MOUSE_BUTTON_DOWN;
                auto& input = it->second.keys;
                if (down && (input.buttons & mask)) continue;
                if (!down && !(input.buttons & mask)) continue;
                if (down) input.buttons |= mask;
                else input.buttons &= static_cast<std::uint8_t>(~mask);
                const auto kind = down ? InputEventType::MouseDown : InputEventType::MouseUp;
                const auto genericButton = static_cast<MouseButton>(button);
                input.events.push_back({
                    .type = kind, .button = genericButton,
                    .clicks = static_cast<std::uint8_t>(event.button.clicks), .x = p.x, .y = p.y
                });
                if (button == SDL_BUTTON_LEFT) {
                    if (down) {
                        p.down = p.pressed = p.inside = p.pressInside = true;
                        p.pressX = p.x;
                        p.pressY = p.y;
                    } else {
                        p.down = false;
                        p.released = true;
                        p.releaseInside = p.inside;
                        p.releaseX = p.x;
                        p.releaseY = p.y;
                    }
                }
            }
        } else if (event.type == SDL_EVENT_KEY_DOWN || event.type == SDL_EVENT_KEY_UP) {
            auto native = event.key.windowID ? event.key.windowID : focused_;
            if (!native && !views_.empty()) native = SDL_GetWindowID(views_.front().window);
            auto it = states_.find(native);
            const auto key = static_cast<std::size_t>(event.key.scancode);
            if (it == states_.end() || !key || key >= detail::WindowInput::keyCount) continue;
            auto& input = it->second.keys;
            input.down[key] = event.type == SDL_EVENT_KEY_DOWN;
            if (input.down[key] && !event.key.repeat) input.pressed[key] = true;
            auto modifiers = KeyModifier::None;
            if (event.key.mod & SDL_KMOD_SHIFT) modifiers = modifiers | KeyModifier::Shift;
            if (event.key.mod & SDL_KMOD_CTRL) modifiers = modifiers | KeyModifier::Control;
            if (event.key.mod & SDL_KMOD_ALT) modifiers = modifiers | KeyModifier::Alt;
            if (event.key.mod & SDL_KMOD_GUI) modifiers = modifiers | KeyModifier::Super;
            if (event.key.mod & SDL_KMOD_MODE) modifiers = modifiers | KeyModifier::Mode;
            input.events.push_back({
                .type = event.type == SDL_EVENT_KEY_DOWN ? InputEventType::KeyDown : InputEventType::KeyUp,
                .key = static_cast<Key>(event.key.scancode), .modifiers = modifiers, .repeat = event.key.repeat,
                .character = event.key.key >= 0 && event.key.key <= 0x10ffff
                    ? static_cast<char32_t>(event.key.key) : char32_t{}
            });
        } else if (event.type == SDL_EVENT_TEXT_INPUT) {
            auto it = states_.find(event.text.windowID ? event.text.windowID : focused_);
            if (it != states_.end())
                it->second.keys.events.push_back({.type = InputEventType::Text, .text = event.text.text});
        } else if (event.type == SDL_EVENT_MOUSE_WHEEL) {
            auto it = states_.find(event.wheel.windowID);
            if (it == states_.end()) continue;
            const auto direction = event.wheel.direction == SDL_MOUSEWHEEL_FLIPPED ? -1.f : 1.f;
            auto modifiers = KeyModifier::None;
            const auto state = SDL_GetModState();
            if (state & SDL_KMOD_SHIFT) modifiers = modifiers | KeyModifier::Shift;
            if (state & SDL_KMOD_ALT) modifiers = modifiers | KeyModifier::Alt;
            it->second.keys.events.push_back({
                .type = InputEventType::MouseWheel, .modifiers = modifiers,
                .x = event.wheel.mouse_x, .y = event.wheel.mouse_y,
                .wheelX = event.wheel.x * direction, .wheelY = event.wheel.y * direction
            });
        } else if (event.type == SDL_EVENT_DROP_FILE) {
            auto it = states_.find(event.drop.windowID);
            if (it != states_.end() && event.drop.data)
                it->second.keys.events.push_back({.type = InputEventType::FileDrop,
                                                  .x = event.drop.x, .y = event.drop.y, .text = event.drop.data});
        }
    }
    if (quit_) host_.requestQuit(host_.context);
    return closed;
}

bool WindowSet::key(std::size_t index, bool pressed) const noexcept {
    if (!index || index >= detail::WindowInput::keyCount) return false;
    if (embedded_) {
        auto window = host_.windows().main();
        return window && (pressed ? window->isKeyPressed(int(index)) : window->isKeyDown(int(index)));
    }
    return pressed ? keyboard_.pressed[index] : keyboard_.down[index];
}

void WindowSet::publish(const WindowView& view, std::uint64_t frames, PresentMode active) {
    const auto& service = *host_.windowService;
    const auto native = SDL_GetWindowID(view.window);
    auto it = states_.find(native);
    if (it == states_.end()) return report(view.id, "Missing window state");
    auto& state = it->second;
    const bool fullscreen = (SDL_GetWindowFlags(view.window) & SDL_WINDOW_FULLSCREEN) != 0;
    if (!fullscreen && state.restoreWidth) {
        if (!SDL_SetWindowSize(view.window, state.restoreWidth, state.restoreHeight))
            report(view.id, SDL_GetError());
        state.restoreWidth = 0;
    }
    int width{}, height{};
    if (!SDL_GetWindowSize(view.window, &width, &height)) report(view.id, SDL_GetError());
    const auto& keys = state.keys;
    if (views_.size() == 1) keyboard_ = keys;
    else for (std::size_t i = 0; i < detail::WindowInput::keyCount; ++i) {
        keyboard_.down[i] |= keys.down[i];
        keyboard_.pressed[i] |= keys.pressed[i];
    }
    auto pointer = state.pointer;
    if (embedded_) {
        pointer.drawableWidth = width;
        pointer.drawableHeight = height;
    } else if (!SDL_GetWindowSizeInPixels(view.window, &pointer.drawableWidth, &pointer.drawableHeight))
        report(view.id, SDL_GetError());
    const float sx = width > 0 ? float(pointer.drawableWidth) / width : 0;
    const float sy = height > 0 ? float(pointer.drawableHeight) / height : 0;
    auto project = [&](float& x, float& y, bool& inside) {
        inside = inside && sx > 0 && sy > 0 && x >= 0 && y >= 0 && x < width && y < height;
        x *= sx;
        y *= sy;
    };
    project(pointer.x, pointer.y, pointer.inside);
    pointer.hasEdgePositions = pointer.pressed || pointer.released;
    if (pointer.pressed) project(pointer.pressX, pointer.pressY, pointer.pressInside);
    if (pointer.released) project(pointer.releaseX, pointer.releaseY, pointer.releaseInside);
    auto* rawClipboard = embedded_ ? nullptr : SDL_GetClipboardText();
    const std::string_view clipboard = rawClipboard ? std::string_view(rawClipboard) : std::string_view{};
    service.publishWithPointer(service.context, view.id, SDL_GetWindowTitle(view.window),
                               std::max(width, 0), std::max(height, 0), focused_ == native, frames, keys, pointer,
                               clipboard);
    SDL_free(rawClipboard);
    service.publishPresentation(service.context, view.id, active, fullscreen);
}

}
