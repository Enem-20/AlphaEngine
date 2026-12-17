#include <Alpha/Engine/Game.hpp>
#if !ALPHA_PS1
#include <charconv>
#include <cstdio>
#include <string_view>
#endif

using namespace Alpha::Engine;

#if !ALPHA_CUSTOM_GAME_CONFIG
GameConfig Alpha::Engine::gameConfig() { return {}; }
#endif

#if !ALPHA_PS1
const char* GameAssets::defaultArchive() noexcept { return ALPHA_GAME_PACK; }
#endif

#if ALPHA_CONSOLE_ENTRY
extern "C" int __real_main(int, char**);
extern "C" int __wrap_main(int argc, char** argv) {
    if (argc > 0 && argv && argv[0]) return __real_main(argc, argv);
    char name[] = ALPHA_GAME_TITLE;
    char* args[]{name, nullptr};
    return __real_main(1, args);
}
#endif

#if !ALPHA_OWN_MAIN
namespace {
int start(const Config& config, const char* executable = nullptr) {
#if ALPHA_DEVICE_ENTRY
    GameDevice device;
    if (!device.open(config, executable)) return 1;
    return runGame(device);
#else
    auto runtime = Game::create(executable, config);
    if (!runtime) {
#if !ALPHA_PS1
        std::fprintf(stderr, "%s\n", runtime.error().c_str());
#endif
        return 1;
    }
    const int code = runGame(*runtime);
#if !ALPHA_PS1
    if (auto info = runtime->graphicsInfo())
        std::fprintf(stdout, "%s, %llu presented\n", backendName(info->backend),
                     static_cast<unsigned long long>(info->presentedFrames));
#endif
    const auto status = runtime->shutdown();
    return code ? code : (status ? 0 : 1);
#endif
}
}

#if ALPHA_PS1
int main() { return start(gameConfig()); }
#else
int main(int argc, char** argv) {
    auto config = gameConfig();
    for (int i=1; i < argc; ++i) {
        const std::string_view option = argv[i];
        if (option == "--headless") config.graphics.backend = GraphicsBackend::None;
        else if (option == "--silent") config.silent = true;
        else if (option == "--frames" && i+1 < argc) {
            std::string_view count = argv[++i];
            const auto end = count.data() + count.size();
            const auto parsed = std::from_chars(count.data(), end, config.frameLimit);
            if (parsed.ec != std::errc{} || parsed.ptr != end || !config.frameLimit) return 2;
        } else if (option == "--backend" && i+1 < argc) {
            const std::string_view name = argv[++i];
            if (name == "vulkan") config.graphics.backend = GraphicsBackend::Vulkan;
            else if (name == "opengl") config.graphics.backend = GraphicsBackend::OpenGL;
            else if (name == "gl21") config.graphics.backend = GraphicsBackend::OpenGL21;
            else if (name == "auto") config.graphics.backend = GraphicsBackend::Auto;
            else return 2;
        } else return 2;
    }
    return start(config, argv[0]);
}
#endif
#endif
