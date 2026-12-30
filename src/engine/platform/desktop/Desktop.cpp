#include "DesktopRuntime.hpp"
#include <Alpha/Engine/detail/DesktopGame.hpp>

namespace Alpha::Engine {
GameDevice::~GameDevice() {
    audio_.close();
    delete runtime_;
}

detail::RuntimeAccess& GameDevice::access() noexcept { return runtime_->engine.access(); }

Status GameDevice::checkThread() const {
    return runtime_ ? runtime_->engine.checkThread() : Status{};
}

Status GameDevice::drainJobs() {
    return runtime_ ? runtime_->engine.jobs().close() : Status{};
}

Status GameDevice::shutdown(detail::SceneCleanup cleanup) {
    if (!runtime_) return {};
    auto status = runtime_->engine.shutdown(cleanup);
    if (access().onOwner() && access().stopped()) audio_.retire();
    return status;
}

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

Settings GameDevice::settings() const noexcept {
    return runtime_ ? runtime_->engine.settings() : Settings(nullptr);
}
Shared GameDevice::shared() const noexcept {
    return runtime_ ? runtime_->engine.shared() : Shared{};
}

Status GameConfig::applySettings(const GamePreferences& settings) {
    Config config;
    GameSettings next;
    next.graphics = settings.graphics;
    next.performance = settings.performance;
    next.hotReload = settings.hotReload;
    if (auto status = config.applySettings(next); !status) return status;
    graphics = config.graphics;
    width = config.width;
    height = config.height;
    fullscreen = config.fullscreen;
    maxFps = config.maxFps;
    msaaSamples = config.msaaSamples;
    presentMode = config.presentMode;
    workers = static_cast<unsigned>(config.workers);
    adaptive = config.adaptive;
    hotReload = std::move(config.hotReload);
    return {};
}

Result<GamePreferences> GameDevice::currentSettings() const {
    if (!runtime_) return fail("Device is not open");
    auto snapshot = runtime_->engine.currentSettings();
    if (!snapshot) return fail(snapshot.error());
    return GamePreferences{std::move(snapshot->graphics), snapshot->performance, std::move(snapshot->hotReload)};
}

Status GameDevice::applySettings(GamePreferences settings) {
    if (!runtime_) return fail("Device is not open");
    auto next = runtime_->engine.currentSettings();
    if (!next) return fail(next.error());
    next->graphics = std::move(settings.graphics);
    next->performance = settings.performance;
    next->hotReload = std::move(settings.hotReload);
    return runtime_->engine.applySettings(std::move(*next));
}

Status GameDevice::saveSettings() const {
    if (!runtime_) return fail("Device is not open");
    return runtime_->engine.saveSettings();
}
Status GameDevice::reloadSettings() {
    if (!runtime_) return fail("Device is not open");
    return runtime_->engine.reloadSettings();
}

detail::ModuleService GameDevice::modules() const noexcept {
    return runtime_ ? runtime_->engine.modules() : detail::ModuleService{};
}

Status GameDevice::watchModules() {
    if (!runtime_) return fail("Device is not open");
    return runtime_->engine.watchModules();
}

bool GameDevice::shouldQuit() const { return !runtime_ || runtime_->engine.shouldQuit(); }
void GameDevice::requestQuit() { if (runtime_) runtime_->engine.requestQuit(); }
RuntimeProfile* GameDevice::profile() noexcept {
    return runtime_ ? runtime_->engine.profile() : nullptr;
}
Result<GraphicsInfo> GameDevice::graphicsInfo() const {
    if (!runtime_) return fail("Device is not open");
    return runtime_->engine.graphicsInfo();
}

Status GameDevice::tick(float dt, const RenderFrame& frame) {
    if (!runtime_) return fail("Device is not open");
    return access().frame([&] { return present(dt, frame); });
}

Status GameDevice::present(float dt, const RenderFrame& frame) {
    auto status = runtime_->engine.present(dt, &frame, {});
    if (remaining_ && !--remaining_) requestQuit();
    return status;
}
}
