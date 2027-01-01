#include "Check.hpp"
#include <Alpha/Engine/Runtime.hpp>
#include <SDL3/SDL_events.h>
#include <SDL3/SDL_video.h>

using namespace Alpha::Engine;

int main(int argc, char** argv) {
    CHECK(argc == 5);
    const std::filesystem::path root = "lua-input-data";
    MUST(writeDocumentFile(root / "input.lua", R"(
        local pressed = Engine.Input.isKeyPressed
        assert(Engine.CullMode.Back == 2 and Engine.Compare.LessEqual == 4 and Engine.StencilOp.Replace == 2)
        function Update()
            local samples = Engine.Renderer.activeMsaaSamples()
            assert(samples == 1 or samples == 2 or samples == 4)
            local indexed = Engine.Renderer.maxIndexedTextures()
            assert(indexed == 0 or (indexed > 0 and Engine.Renderer.backend() == "Vulkan"))
            self.setScale(samples, 1, 1)
            if pressed(Key.Space) then
                local x = self.position()
                self.setPosition(x + 1, 0, 0)
            end
            assert(not Engine.Input.isKeyDown(Key.Space))
        end
    )"));
    Config config{.workers = 4, .assetRoot = root, .msaaSamples = 4};
    config.graphics.backend = std::string_view(argv[4]) == "gl" ?
        GraphicsBackend::OpenGL33 : GraphicsBackend::Vulkan;
    auto runtime = MUST(Runtime::create(config));
    for (int i : {1, 2, 3}) MUST(runtime.loadModule(argv[i]));
    std::vector<GameObject*> objects;
    for (int i = 0; i < 16; ++i) {
        auto* object = MUST(runtime.createObject("player"));
        MUST(object->addBehaviour("Lua", "input.lua"));
        objects.push_back(object);
    }
    MUST(runtime.tick(0.01f));
    const auto samples = MUST(runtime.graphicsInfo()).activeMsaaSamples;
    for (auto* object : objects) CHECK(object->transform().scale.x == samples);
    auto tap = [](bool repeat, SDL_WindowID window = 0, SDL_Scancode key = SDL_SCANCODE_SPACE) {
        SDL_Event event{};
        event.type = SDL_EVENT_KEY_DOWN;
        event.key.windowID = window;
        event.key.scancode = key;
        event.key.repeat = repeat;
        CHECK(SDL_PushEvent(&event));
        event.type = SDL_EVENT_KEY_UP;
        CHECK(SDL_PushEvent(&event));
    };
    tap(false);
    MUST(runtime.tick(0.01f));
    tap(true);
    MUST(runtime.tick(0.01f));
    MUST(runtime.tick(0.01f));
    for (auto* object : objects) CHECK(object->transform().position.x == 1);

#if ALPHA_DOCUMENT_FORMATS
    auto* center = MUST(runtime.createObject("center"));
    MUST(center->addBehaviour("Lua", "controls.lua"));
    MUST(writeDocumentFile(root / "preferences.lua", R"(
        function Start()
            local options = engine.settings()
            options.graphics.vsync = false
            options.controls = { sensitivity = 0.8 }
            assert(options.apply())
        end
    )"));
    MUST(center->addBehaviour("Lua", "preferences.lua"));
    MUST(runtime.tick(0.01f));
    CHECK(!MUST(runtime.currentSettings()).graphics.vsync);
    tap(false, 0, SDL_SCANCODE_RIGHT);
    MUST(runtime.tick(0.01f));
    MUST(runtime.tick(0.01f));
    CHECK(center->transform().position.x == 16);
    MUST(runtime.destroyObject(center->id()));
    auto video = MUST(runtime.settings().get<VideoSettings>());
    CHECK(video.mode() == PresentMode::Immediate);
    video.vsync = true;
    MUST(runtime.settings().set(video));
    MUST(runtime.tick(0.01f));
#endif

    MUST(writeDocumentFile(root / "windows.lua", R"(
        local windows = engine.windows()
        local main = assert(windows.main())
        local secondary, caption
        local frame = 0
        local function failed(result, reason)
            assert(result == nil and type(reason) == "string" and #reason > 0)
        end
        function Start()
            assert(main.title() == Engine.Window.title())
            assert(main.width() == Engine.Window.width() and main.height() == Engine.Window.height())
            failed(windows.create("zero", 0, 10))
            failed(windows.create("huge", 2^32, 10))
            secondary = assert(engine.windows().create(main.title(), 200, 160))
            caption = secondary.title
            assert(main.id() ~= secondary.id() and caption() == main.title())
            assert(not pcall(function() secondary.id = main.id() end))
            assert(secondary.setTitle("Preview") and secondary.setSize(320, 240))
            assert(secondary.width() == 320 and secondary.height() == 240)
            failed(secondary.setSize(-1, 240))
            failed(secondary.setSize(1.5, 240))
            failed(secondary.setCamera(0, 0, 0))
            failed(secondary.setCamera(math.huge, 0))
            assert(secondary.setCamera(1, 2) and secondary.camera().zoom == 1)
            assert(secondary.setCamera(10, -5, 2))
            assert(secondary.presentMode() == "immediate" and secondary.vsync() == false)
            failed(secondary.activePresentMode())
            failed(secondary.setPresentMode("unsupported"))
            failed(secondary.setVsync(1))
            failed(secondary.setFullscreen("false"))
            assert(secondary.setVsync(true) and secondary.presentMode() == "fifo")
            assert(secondary.setPresentMode("mailbox") and secondary.vsync())
            assert(secondary.setFullscreen(true) and secondary.fullscreen())
            assert(secondary.setFullscreen(false) and secondary.fullscreen() == false)
            assert(main.presentMode() == "fifo" and main.vsync())
        end
        function Update()
            frame = frame + 1
            local focused = windows.focused()
            if focused then assert(focused.isFocused()) end
            assert(engine.windows().main().id() == main.id() and main.isOpen())
            if frame <= 4 then
                assert(windows.count() == 2 and windows.get(secondary.id()).id() == secondary.id())
                assert(secondary.isOpen() and caption() == "Preview")
                assert(type(secondary.presentedFrames()) == "number")
                assert(secondary.presentMode() == "mailbox")
                if frame == 3 then
                    assert(type(secondary.activePresentMode()) == "string")
                    assert(secondary.isFullscreen() == false)
                end
                local camera = assert(secondary.camera())
                assert(camera.x == 10 and camera.y == -5 and camera.zoom == 2)
                assert(not main.isKeyPressed(Key.Space) and not secondary.isKeyDown(Key.Space))
                assert(secondary.isKeyPressed(Key.Space) == (frame == 4))
                if frame == 4 then assert(secondary.close()) end
            else
                assert(windows.count() == 1 and not secondary.isOpen())
                failed(windows.get(secondary.id()))
                failed(secondary.setTitle("gone"))
                failed(secondary.setPresentMode("fifo"))
                failed(secondary.activePresentMode())
                failed(caption())
                self.setPosition(42, 0, 0)
            end
        end
    )"));
    auto* controller = MUST(runtime.createObject("windows"));
    MUST(controller->addBehaviour("Lua", "windows.lua"));
    MUST(runtime.tick(0.01f));
    MUST(runtime.loadModule(argv[3]));
    MUST(runtime.tick(0.01f));
    int count{};
    SDL_Window** list = SDL_GetWindows(&count);
    CHECK(list);
    SDL_WindowID preview{};
    for (int i = 0; i < count; ++i)
        if (std::string_view(SDL_GetWindowTitle(list[i])) == "Preview") preview = SDL_GetWindowID(list[i]);
    SDL_free(list);
    CHECK(preview);
    tap(false, preview);
    for (int i = 0; i < 3; ++i) MUST(runtime.tick(0.01f));
    CHECK(controller->transform().position.x == 42 && !runtime.shouldQuit());
}
