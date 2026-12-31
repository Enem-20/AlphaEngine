#include "DesktopRuntime.hpp"
#include <Alpha/Engine/detail/DesktopGame.hpp>

#include "HostServices.inc"

namespace Alpha::Engine {
Status GameDevice::open(const GameConfig& config, const char* executable) {
    const auto* title = config.windowTitle ? config.windowTitle : config.title;
    if (runtime_ || !title) return fail("Invalid device configuration");
    Config options;
    options.assetRoot = ALPHA_PORTABLE_ASSET_ROOT;
    options.settingsFile = config.settingsFile ? config.settingsFile : ALPHA_GAME_SETTINGS;
    options.graphics = config.graphics;
    options.headless = config.headless || config.graphics.backend == GraphicsBackend::None;
    options.width = config.width;
    options.height = config.height;
    options.windowTitle = title;
    options.adaptive = config.adaptive;
    options.hotReload = config.hotReload;
    options.workers = config.workers;
    options.maxFps = config.maxFps;
    options.presentMode = config.presentMode;
    options.msaaSamples = config.msaaSamples;
    options.fullscreen = config.fullscreen;
    auto runtime = DesktopGame::create(executable, std::move(options));
    if (!runtime) return fail(runtime.error());
    const bool silent = config.silent || config.headless || config.graphics.backend == GraphicsBackend::None;
    if (auto status = audio_.initialize(silent, GameAudio::Activation::OnUpload); !status) return status;
    remaining_ = config.frameLimit;
    runtime_ = new (std::nothrow) Desktop{std::move(*runtime)};
    if (!runtime_) {
        audio_.close();
        return fail("Could not allocate runtime");
    }
    windowService_ = runtime_->engine.windows();
    jobs_.bind(runtime_->engine.jobs());
    return {};
}

Result<GameCapabilities> GameDevice::capabilities() const {
    if (!runtime_) return fail("Device is not open");
    auto result = runtime_->engine.capabilities();
    if (!result) return result;
    result->workers = static_cast<unsigned>(jobs_.workerCount());
#if ALPHA_PORTABLE_LUA
    result->lua = true;
#endif
    return result;
}

Result<GraphicsInfo> GameDevice::graphicsInfo() const {
    if (!runtime_) return fail("Device is not open");
    return runtime_->engine.graphicsInfo();
}


Status GameDevice::present(float dt, const RenderFrame& frame) {
    auto status = runtime_->engine.present(dt, &frame, {});
    if (remaining_ && !--remaining_) requestQuit();
    return status;
}
}
