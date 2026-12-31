#include "FixedDevice.hpp"

namespace Alpha::Engine {
namespace {
Android::Surface* screen{};
GameDevice* owner{};
}

void Android::attach(Surface* next) noexcept { screen = next; }

GameDevice::~GameDevice() { (void)shutdown(); }
Status GameDevice::checkThread() const { return access_.checkThread(); }
Status GameDevice::drainJobs() { return jobs_.waitIdle(); }

Status GameDevice::open(const GameConfig& config, const char*) {
    if (owner || !screen) return fail("Fixed Android display unavailable");
    if (config.width != 320 || config.height != 240 || config.workers > 1)
        return fail("Expected a 320x240 fixed game");
    if (auto status = preferences_.configure(config.title, config.maxFps); !status) return status;
    owner = this;
    quit_ = false;
    limit_ = config.frameLimit;
    return {};
}
Status GameDevice::shutdown(detail::SceneCleanup cleanup) {
    if (owner != this) return {};
    return access_.shutdown([&] {
        quit_ = true;
        preferences_.close();
        auto idle = drainJobs();
        auto closed = cleanup();
        owner = nullptr;
        return idle ? closed : idle;
    });
}
Status GameDevice::present(float dt, const RenderFrame& frame) {
    if (owner != this || !screen || !(dt >= 0) || frame.window > 1) return fail("Invalid Android frame");
    if (!screen->raster.render(frame, screen->pixels, screen->width, screen->height, screen->stride))
        return fail("Failed to render the Android game frame");
    ++info_.presentedFrames;
    if (limit_ && info_.presentedFrames >= limit_) requestQuit();
    return {};
}
Status GameDevice::tick(float dt, const RenderFrame& frame) {
    return access_.frame([&] { return present(dt, frame); });
}
Result<GraphicsInfo> GameDevice::graphicsInfo() const {
    if (owner != this) return fail("Display is closed");
    return info_;
}
Result<GameCapabilities> GameDevice::capabilities() const {
    if (owner != this) return fail("Display is closed");
    return GameCapabilities{info_, 1};
}
GameInput GameDevice::input(unsigned port) const { return !port && screen ? screen->pad : GameInput{}; }
bool GameDevice::shouldQuit() const { return owner != this || quit_; }
void GameDevice::requestQuit() { quit_ = true; }
Settings GameDevice::settings() const noexcept {
    return Settings(owner == this ? &preferences_.service : nullptr);
}
void GameAudio::deactivate() {}
}
