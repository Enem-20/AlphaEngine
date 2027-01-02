#include "Check.hpp"
#include "../src/engine/graphics/DebugWindowInput.hpp"
#include "../src/engine/graphics/WindowRegistry.hpp"
#include "WindowSet.hpp"
#include <SDL3/SDL.h>
#include <chrono>

using namespace Alpha::Engine;

namespace {
struct Backend {
    SDL_Window* primary = SDL_CreateWindow("Main", 320, 180, SDL_WINDOW_HIDDEN);
    SDL_Window* secondary{};
    SDL_Window* mainWindow() const { return primary; }
    Result<SDL_Window*> addWindow(WindowId, const char* title, int width, int height, PresentMode) {
        secondary = SDL_CreateWindow(title, width, height, SDL_WINDOW_HIDDEN);
        CHECK(secondary);
        return secondary;
    }
    Status removeWindow(WindowId) {
        SDL_DestroyWindow(secondary);
        secondary = nullptr;
        return {};
    }
    std::uint64_t presentedFrames(WindowId) const { return 1; }
    PresentMode activePresentMode(WindowId) const { return PresentMode::Immediate; }
};

void button(SDL_WindowID window, bool down, float x, float y, Uint8 key = SDL_BUTTON_LEFT) {
    SDL_Event event{};
    event.type = down ? SDL_EVENT_MOUSE_BUTTON_DOWN : SDL_EVENT_MOUSE_BUTTON_UP;
    event.button.windowID = window;
    event.button.button = key;
    event.button.down = down;
    event.button.x = x;
    event.button.y = y;
    CHECK(SDL_PushEvent(&event));
}

void windowEvent(SDL_WindowID window, SDL_EventType type) {
    SDL_Event event{};
    event.type = type;
    event.window.windowID = window;
    CHECK(SDL_PushEvent(&event));
}

void debugInput() {
    namespace fs = std::filesystem;
    using Event = InputEventType;
    const auto folder = fs::temp_directory_path() /
        ("alpha-input-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    CHECK(fs::create_directory(folder));
    Authoring::DebugStream editor, renderer;
    MUST(editor.create(folder));
#if defined(__linux__)
    CHECK(fs::file_size(folder / "game.stream") < 1024);
#endif
    auto source = detail::DebugWindowInput::open(folder);
    CHECK(source);
    MUST(renderer.connect(folder));
    const std::uint8_t rgba[]{10, 20, 30, 255, 40, 50, 60, 255};
    std::span<const std::uint8_t> pixels;
    unsigned width{}, height{};
    CHECK(renderer.write(rgba, 1, 2, true));
    CHECK(editor.read(pixels, width, height) && width == 1 && height == 2);
    CHECK(pixels.size() == 8 && pixels[0] == 40 && pixels[4] == 10);
    CHECK(!editor.read(pixels, width, height));
    detail::WindowInput input{};
    PointerState pointer{};
    bool focused = false;
    auto poll = [&](int w = 640, int h = 360) {
        focused = source->poll(input, pointer, w, h, focused);
    };
    editor.send({.type = Event::MouseDown, .button = MouseButton::Left, .x = 600, .y = 340});
    poll();
    CHECK(focused && pointer.inside && pointer.down && pointer.pressed);
    poll(320, 180);
    CHECK(!pointer.inside && pointer.down && !pointer.pressed);
    poll();
    CHECK(pointer.inside && pointer.down);
    for (unsigned i = 0; i < 510; ++i) editor.send({.type = Event::MouseMotion});
    poll();
    std::string text(255, 'a');
    text += "猫";
    text.append(800, 'b');
    editor.send({.type = Event::Text, .text = text});
    editor.send({.type = Event::KeyDown, .key = Key::A});
    poll();
    CHECK(input.events.size() == 2 && input.events[0].text == text && input.down[unsigned(Key::A)]);
    editor.send({.type = Event::Text, .text = std::string(150000, 'x')});
    poll();
    CHECK(!focused && !pointer.down && !pointer.inside && !input.down[unsigned(Key::A)]);
    CHECK(input.events.size() == 1 && input.events[0].type == Event::FocusLost);
    editor.send({.type = Event::Text, .text = text});
    poll();
    CHECK(focused && !pointer.inside && input.events.size() == 1 && input.events[0].text == text);
    editor.close();
    poll();
    CHECK(!focused && !renderer.active());
    source.reset();
    renderer.close();
    CHECK(fs::is_empty(folder));
    CHECK(fs::remove(folder));
}
}

int main() {
    debugInput();
    CHECK(SDL_SetHintWithPriority(SDL_HINT_VIDEO_DRIVER, "dummy", SDL_HINT_OVERRIDE));
    CHECK(SDL_Init(SDL_INIT_VIDEO));
    Backend backend;
    CHECK(backend.primary);
    std::atomic_bool quit{};
    detail::WindowRegistry registry(quit);
    registry.connect("Main", 320, 180, PresentMode::Immediate, false);
    Host host{.reportError = [](void*, const char* text) noexcept { test::failed(text, __FILE__, __LINE__); },
              .windowService = &registry.service};
    auto main = MUST(host.windows().main());
    auto other = MUST(host.windows().create("Preview", 120, 90));
    MUST(other.setCamera(60, 80, 2));
    Render::WindowSet windows(host);
    Render::Snapshot scene(1);
    auto frame = [&] {
        MUST(windows.render(backend, scene, {}, [](auto) { return Status{}; }));
    };
    frame();
    const auto first = SDL_GetWindowID(backend.primary), second = SDL_GetWindowID(backend.secondary);
    CHECK(first && second);
    // The dummy driver cannot create system cursors. Hovering a field must
    // still allow the frame and subsequent pointer events to be processed.
    MUST(main.setCursor(CursorShape::Text));
    frame();
    MUST(main.setCursor(CursorShape::Arrow));
    windowEvent(second, SDL_EVENT_WINDOW_FOCUS_GAINED);
    button(second, true, 17.5f, 20);
    button(first, true, 3, 4, SDL_BUTTON_RIGHT);
    frame();
    auto p = MUST(other.pointer());
    CHECK(p.drawableWidth == 120 && p.drawableHeight == 90 && p.x == 17.5f && p.y == 20);
    CHECK(p.inside && p.down && p.pressed && !p.released && MUST(other.pointer()).pressed);
    CHECK(p.hasEdgePositions && p.pressInside && p.pressX == 17.5f && p.pressY == 20);
    CHECK(!MUST(main.pointer()).down && MUST(main.pointer()).drawableWidth == 320);
    SDL_Event move{};
    move.type = SDL_EVENT_MOUSE_MOTION;
    move.motion.windowID = second;
    move.motion.x = -8;
    move.motion.y = 41;
    CHECK(SDL_PushEvent(&move));
    frame();
    p = MUST(other.pointer());
    CHECK(!p.inside && p.down && !p.pressed && !p.released && p.x == -8 && p.y == 41);
    CHECK(!p.hasEdgePositions && !p.pressInside && !p.releaseInside);
    button(second, false, -12, 41);
    frame();
    p = MUST(other.pointer());
    CHECK(!p.inside && !p.down && !p.pressed && p.released);
    CHECK(p.hasEdgePositions && !p.releaseInside && p.releaseX == -12 && p.releaseY == 41);
    button(second, true, 11, 12);
    button(second, false, 94, 17);
    move.motion.x = 50;
    move.motion.y = 42;
    CHECK(SDL_PushEvent(&move));
    frame();
    p = MUST(other.pointer());
    CHECK(p.inside && !p.down && p.pressed && p.released);
    CHECK(p.hasEdgePositions && p.pressInside && p.releaseInside);
    CHECK(p.pressX == 11 && p.pressY == 12 && p.releaseX == 94 && p.releaseY == 17);
    CHECK(p.x == 50 && p.y == 42);
    button(second, true, 1, 2);
    frame();
    windowEvent(second, SDL_EVENT_WINDOW_MOUSE_LEAVE);
    button(second, false, 1, 2);
    button(second, true, 65, 6);
    frame();
    p = MUST(other.pointer());
    CHECK(p.down && p.pressed && p.released && p.inside && p.hasEdgePositions);
    CHECK(!p.releaseInside && p.releaseX == 1 && p.releaseY == 2);
    CHECK(p.pressInside && p.pressX == 65 && p.pressY == 6);
    windowEvent(second, SDL_EVENT_WINDOW_FOCUS_LOST);
    button(second, false, 1, 2);
    frame();
    p = MUST(other.pointer());
    CHECK(!p.inside && !p.down && !p.pressed && !p.released);
    CHECK(!p.hasEdgePositions);
    MUST(other.close());
    CHECK_ERROR(other.pointer());
    button(second, true, 7, 8);
    frame();
    CHECK(!MUST(main.pointer()).pressed && !backend.secondary);

    button(first, true, 8, 9);
    frame();
    CHECK(MUST(main.pointer()).down);
    detail::WindowInput keys;
    keys.pressed[unsigned(Key::W)] = keys.down[unsigned(Key::W)] = true;
    keys.buttons = 1;
    keys.events.push_back({.type = InputEventType::KeyDown, .key = Key::W});
    registry.service.publishWithPointer(&registry, main.id(), nullptr, 320, 180, true, 2, keys, MUST(main.pointer()), {});
    CHECK(main.isKeyDown(Key::W) && main.isKeyPressed(Key::W) && main.isFocused());
    CHECK(!registry.inputMuted());
    registry.muteInput(true);
    CHECK(registry.inputMuted());
    CHECK(!main.isKeyDown(Key::W) && !main.isKeyPressed(Key::W) && !main.isFocused());
    CHECK(!MUST(main.pointer()).down && MUST(main.pointer()).drawableWidth == 320);
    CHECK(MUST(main.input()).events.empty() && !MUST(main.input()).buttons);
    CHECK_ERROR(host.windows().focused());
    registry.muteInput(false);
    CHECK(!registry.inputMuted());
    CHECK(main.isKeyDown(Key::W) && main.isFocused() && MUST(main.pointer()).down);
    CHECK(MUST(main.input()).events.size() == 1 && MUST(main.input()).buttons == 1);
    registry.connect("Main", 320, 180, PresentMode::Immediate, false);
    CHECK(!MUST(main.pointer()).down);
    registry.service.publish(registry.service.context, main.id(), "Main", 320, 180, true, 2, {});
    CHECK(!MUST(main.pointer()).inside);
    registry.disconnect();
    CHECK_ERROR(main.pointer());
    SDL_DestroyWindow(backend.primary);
    SDL_Quit();
}
