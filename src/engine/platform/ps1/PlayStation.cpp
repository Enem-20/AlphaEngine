#include "Hardware.hpp"
#include <Alpha/Engine/GameDevice.hpp>
#include <psxapi.h>
#include <psxpad.h>

namespace Alpha::Engine {
namespace {
GameDevice* owner{};
alignas(4) unsigned char pads[2][36];

void poll(unsigned port, GameInput& input) {
    auto* pad = reinterpret_cast<const volatile PADTYPE*>(pads[port]);
    unsigned short keys = 0;
    if (pad->stat == 0 && (pad->type == PAD_ID_DIGITAL || pad->type == PAD_ID_ANALOG ||
                           pad->type == PAD_ID_ANALOG_STICK)) keys = ~pad->btn;
    input.pressed = keys & ~input.buttons;
    input.buttons = keys;
}
}

GameDevice::~GameDevice() { (void)shutdown(); }

Status GameDevice::checkThread() const { return {}; }
Status GameDevice::drainJobs() { return jobs_.waitIdle(); }

Status GameDevice::shutdown(detail::SceneCleanup cleanup) {
    if (owner != this) return {};
    return access_.shutdown([&] {
        quit_ = true;
        preferences_.close();
        auto idle = drainJobs();
        auto closed = cleanup();
        StopPAD();
        owner = nullptr;
        audio_.retire();
        return idle ? closed : idle;
    });
}

Status GameDevice::open(const GameConfig& config, const char*) {
    if (owner) return fail("PlayStation video already open");
    if (config.graphics.backend != GraphicsBackend::Auto && config.graphics.backend != GraphicsBackend::PlayStation)
        return fail("Graphics backend unavailable on PlayStation");
    if (config.headless || config.width != 320 || config.height != 240 || config.workers > 1 ||
        config.presentMode != PresentMode::Fifo || config.msaaSamples != 1)
        return fail("Unsupported PlayStation configuration");
    const auto* title = config.windowTitle ? config.windowTitle : config.title;
    const auto* key = config.settingsFile ? config.settingsFile : title;
    if (auto status = preferences_.configure(key, config.maxFps); !status) return status;
    Render::initializeVideo();
    if (auto status = audio_.open(config.silent); !status) return status;
    pads[0][0] = pads[1][0] = 0xff;
    InitPAD(pads[0], 34, pads[1], 34);
    StartPAD();
    ChangeClearPAD(0);
    info_.backend = GraphicsBackend::PlayStation;
    quit_ = false;
    limit_ = config.frameLimit;
    owner = this;
    return {};
}

GameInput GameDevice::input(unsigned port) const { return port < 2 ? pads_[port] : GameInput{}; }
bool GameDevice::shouldQuit() const { return owner != this || quit_; }
void GameDevice::requestQuit() { quit_ = true; }
Result<GraphicsInfo> GameDevice::graphicsInfo() const {
    if (owner != this) return fail("Device is not open");
    return info_;
}

Settings GameDevice::settings() const noexcept {
    return Settings(owner == this ? &preferences_.service : nullptr);
}

#if __has_include(<string>)
Status GameConfig::applySettings(const GamePreferences& settings) {
    const auto& g = settings.graphics;
    if (g.backend != "auto" && g.backend != "ps1") return fail("Graphics backend unavailable on PlayStation");
    if (g.width != 320 || g.height != 240 || g.msaaSamples != 1 || !g.fullscreen ||
        (g.presentMode != "auto" && g.presentMode != "fifo") || g.mode() != PresentMode::Fifo)
        return fail("PlayStation requires 320x240 fullscreen with FIFO and no MSAA");
    if (settings.performance.workers > 1 || settings.performance.adaptive)
        return fail("PlayStation uses one worker");
    if (g.maxFps && 60 % g.maxFps) return fail("PlayStation FPS limit must be zero or a divisor of 60");
    graphics.backend = GraphicsBackend::PlayStation;
    width = g.width;
    height = g.height;
    fullscreen = true;
    presentMode = g.mode();
    msaaSamples = g.msaaSamples;
    maxFps = g.maxFps;
    adaptive = false;
    workers = 1;
    return {};
}

Result<GamePreferences> GameDevice::currentSettings() const {
    if (owner != this) return fail("Device is not open");
    GamePreferences result;
    result.graphics = {"ps1", true, "fifo", settings().maxFps(), true, 320, 240, 1};
    result.performance = {1, false};
    return result;
}

Status GameDevice::applySettings(GamePreferences next) {
    GameConfig config;
    if (auto status = config.applySettings(next); !status) return status;
    return settings().setMaxFps(config.maxFps);
}
#endif

Status GameDevice::saveSettings() const { return settings().save(); }
Status GameDevice::reloadSettings() { return settings().reload(); }

Status GameDevice::watchModules() { return fail("Module hot reload unavailable on PlayStation"); }

Status GameDevice::tick(float dt, const RenderFrame& frame) {
    return access_.frame([&] { return present(dt, frame); });
}

Status GameDevice::present(float dt, const RenderFrame& frame) {
    if (owner != this || !(dt >= 0)) return fail("Invalid tick");
    if (frame.window > 1) return fail("Unknown window ID");
    if (auto status = Render::present(frame, preferences_.interval(), camera_); !status) return status;
    ++info_.presentedFrames;
    if (limit_ && info_.presentedFrames >= limit_) requestQuit();
    info_.peakRecordingWorkers = info_.peakCommandBuffers = 1;
    poll(0, pads_[0]);
    poll(1, pads_[1]);
    return {};
}
}
