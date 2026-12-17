#include <Alpha/Engine/Game.hpp>

using namespace Alpha::Engine;

namespace {
GameFrame render;
constexpr std::uint8_t rgba[]{255,0,0,255, 0,0,0,127, 0,255,0,255, 0,0,255,255};
static_assert(TexturePage::pack(rgba) == pixel(0xff0000) && !TexturePage::pack(rgba + 4));
}

int Alpha::Engine::runGame(GameDevice& device) {
    auto caps = device.capabilities();
    auto& jobs = device.jobs();
    if (!caps || !caps->workers || caps->workers != jobs.workerCount() || caps->lua != GameLua::available()) return 1;
    if (device.open() || Game::canWatchModules != caps->moduleHotReload || bool(device.watchModules()) != caps->moduleHotReload) return 2;
    GameTask<int> task = jobs.submit([] { return 42; });
    task.wait();
    if (!task.valid() || task.get() != 42 || task.valid() || !jobs.waitIdle()) return 3;
    unsigned values[256]{};
    if (!jobs.parallelFor(256, [&](auto i) { values[i] = unsigned(i) + 1; }, 8)) return 4;
    for (unsigned i = 0; i < 256; ++i) if (values[i] != i + 1) return 5;
    unsigned char data[64]{};
    auto bytes = GameArchive::save(data, sizeof(data), values[2]);
    unsigned restored{};
    if (!bytes || !GameArchive::load(data, *bytes, restored) || restored != 3) return 6;
    auto windows = device.windows();
    render.begin({nullptr, 2, 2, 1, rgba});
    if (!render.fill(0, 0, 30, 30, 0x38d4be) || !render.draw(Transform{}, Sprite{0,0,2,2,2})) return 7;
    if (windows.get(~0u) || device.tick(0, render.frame(~0u))) return 8;
    if (caps->graphics.backend == GraphicsBackend::None) {
        if (windows.count() || windows.main() || windows.create("extra", 64, 64) ||
            caps->multipleWindows || caps->programmableShaders) return 9;
        return device.tick(0, render.frame()) ? 0 : 10;
    }
    auto main = windows.main();
    if (!main || !main->isOpen() || !windows.get(main->id()) || windows.count() != 1) return 11;
    if (main->isKeyPressed(-1) || main->isKeyDown(-1) || main->setCamera(1, 2, 0) ||
        !main->setCamera(1, 2, 1.5f)) return 20;
    auto camera = main->camera();
    if (!camera || *camera != Camera2D{1, 2, 1.5f} || !main->setCamera(0, 0)) return 21;
#if __has_include(<string_view>)
    if (!main->presentMode() || main->setPresentMode("invalid")) return 22;
#endif
    auto width = main->width(), height = main->height();
    if (!width || !height || *width != gameConfig().width || *height != gameConfig().height ||
        !main->setSize(*width, *height)) return 12;
#if __has_include(<string>)
    auto extra = windows.create(std::string("extra"), 64, 64);
#else
    auto extra = windows.create("extra", 64, 64);
#endif
    if (bool(extra) != caps->multipleWindows) return 13;
    if (extra) {
        if (windows.count() != 2 || !extra->setTitle("second") || !extra->setSize(128, 96)) return 14;
        for (unsigned i = 0; i < 3; ++i)
            if (!device.tick(0, render.frame(extra->id()))) return 15;
        auto frames = extra->presentedFrames();
        if (!frames || !*frames || !extra->close()) return 16;
    } else {
        if (!caps->hardwareProjection || caps->programmableShaders || jobs.setAdaptive(true) ||
            main->setSize(640, 480) || main->setVsync(false) || main->setFullscreen(false)) return 17;
    }
    if (!device.tick(0, render.frame(main->id()))) return 18;
#if __has_include(<string_view>)
    if (!main->activePresentMode()) return 23;
#endif
    auto shown = main->presentedFrames();
    if (!shown || !*shown || !main->close() || !device.shouldQuit()) return 19;
    return 0;
}
