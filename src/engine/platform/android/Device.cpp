#include "Device.hpp"
#include "Canvas.hpp"
#include <Alpha/Engine/Runtime.hpp>

namespace Alpha::Engine {
namespace {
Android::Surface* screen{};

struct Display {
    detail::WindowInfo info{};
    std::string title;
    detail::WindowPresentation presentation{PresentMode::Fifo, true};
    GameDevice* owner{};
    const detail::WindowService service{
        this,
        [](void*) noexcept -> std::size_t { return 1; },
        [](void*, bool) noexcept -> WindowId { return 1; },
        [](void* ctx, WindowId id, detail::WindowInfo* info, detail::CopyTitle copy, void* dest) noexcept {
            if (id != 1) return false;
            auto& display = *static_cast<Display*>(ctx);
            if (info) *info = display.info;
            if (copy) copy(dest, display.title.c_str());
            return true;
        },
        [](void*, WindowId, int, bool) noexcept { return false; },
        [](void* ctx, detail::WindowEdit& edit) noexcept -> const char* {
            auto& display = *static_cast<Display*>(ctx);
            if (edit.id != 1) return "Android supports one surface";
            switch (edit.op) {
            case detail::WindowOp::Camera: display.info.camera = edit.camera; break;
            case detail::WindowOp::Title: display.title = edit.title; break;
            case detail::WindowOp::Close: display.owner->requestQuit(); break;
            default: return "Unsupported Android window operation";
            }
            return nullptr;
        },
        nullptr, nullptr, nullptr,
        [](void* ctx, WindowId id, bool, detail::WindowPresentation* out) noexcept -> const char* {
            if (id != 1) return "Invalid Android surface";
            *out = static_cast<Display*>(ctx)->presentation;
            return nullptr;
        },
        [](void*, WindowId id, PointerState* state) noexcept {
            if (id != 1 || !screen) return false;
            *state = screen->pointer;
            return true;
        }};
};
}

struct GameDevice::Desktop {
    detail::DesktopHost engine;
    Display display;
    Android::Canvas canvas;
};
}
#include "HostServices.inc"

namespace Alpha::Engine {
void Android::attach(Surface* next) noexcept { screen = next; }

Status GameDevice::open(const GameConfig& config, const char*) {
    const auto* title = config.windowTitle ? config.windowTitle : config.title;
    if (runtime_ || !screen || !title || !config.width || !config.height)
        return fail("Invalid Android device configuration");
    Config options;
    options.assetRoot = Android::saveDirectory();
    options.settingsFile = options.assetRoot / (config.settingsFile ? config.settingsFile : "settings.json");
    options.watchSettings = false;
    options.windowTitle = title;
    options.width = config.width;
    options.height = config.height;
    options.headless = true; // NativeActivity owns the surface and the frame clock.
    options.maxFps = config.maxFps;
    options.workers = config.workers ? config.workers : 2;
    options.adaptive = config.adaptive;
    auto runtime = detail::DesktopHost::create(std::move(options), nullptr, nullptr);
    if (!runtime) return fail(runtime.error());
    if (auto status = audio_.initialize(config.silent, GameAudio::Activation::OnUpload); !status) return status;
    runtime_ = new (std::nothrow) Desktop{std::move(*runtime)};
    if (!runtime_) {
        audio_.close();
        return fail("Cannot allocate Android runtime");
    }
    auto& display = runtime_->display;
    display.info = {1, config.width, config.height, {}, 0, true};
    display.title = title;
    display.owner = this;
    windowService_ = Windows(&display.service);
    remaining_ = config.frameLimit;
    jobs_.bind(runtime_->engine.jobs());
    return {};
}

GameInput GameDevice::input(unsigned port) const {
    return !port && screen && runtime_ ? screen->pad : GameInput{};
}

Result<GraphicsInfo> GameDevice::graphicsInfo() const {
    if (!runtime_) return fail("Device is not open");
    return GraphicsInfo{.presentedFrames = runtime_->display.info.presented};
}

Result<GameCapabilities> GameDevice::capabilities() const {
    auto info = graphicsInfo();
    if (!info) return fail(info.error());
    return GameCapabilities{.graphics = *info, .workers = unsigned(jobs_.workerCount()), .lua = true};
}

Status GameDevice::present(float dt, const RenderFrame& frame) {
    if (!runtime_ || !screen || !(dt >= 0) || frame.window > 1) return fail("Invalid Android frame");
    auto& info = runtime_->display.info;
    auto status = runtime_->canvas.render(frame, screen->pixels, screen->width, screen->height,
                                          screen->stride, info.camera, 0, &jobs_);
    if (!status) return status;
    ++info.presented;
    if (remaining_ && !--remaining_) requestQuit();
    return {};
}
}
