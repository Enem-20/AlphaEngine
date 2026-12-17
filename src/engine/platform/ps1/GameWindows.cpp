#include <Alpha/Engine/GameDevice.hpp>
#include <Alpha/Engine/GameWindows.hpp>

namespace Alpha::Engine {
namespace {
constexpr std::uint32_t screenId = 1;
constexpr GameButton controllerButton(int key) noexcept {
    for (const auto& binding : detail::gamepadKeys)
        if (binding.scancodes[0] == key) return binding.button;
    return GameButton{};
}
constexpr auto screenWidth = GameConfig{}.width;
constexpr auto screenHeight = GameConfig{}.height;
}

std::size_t GameWindows::count() const noexcept { return device_ && device_->graphicsInfo() ? 1 : 0; }
Result<GameWindow> GameWindows::main() const { return get(screenId); }
Result<GameWindow> GameWindows::focused() const { return main(); }
Result<GameWindow> GameWindows::get(std::uint32_t id) const {
    if (id != screenId) return fail("Unknown window ID");
    if (!count()) return fail("Device is not open");
    return GameWindow(*device_);
}
Result<GameWindow> GameWindows::create(const char*, std::uint32_t, std::uint32_t) const {
    return fail("PlayStation supports only one display");
}

std::uint32_t GameWindow::id() const noexcept { return screenId; }
bool GameWindow::isOpen() const noexcept { return device_->graphicsInfo().has_value(); }
Result<std::uint32_t> GameWindow::width() const { return screenWidth; }
Result<std::uint32_t> GameWindow::height() const { return screenHeight; }
Result<decltype(GraphicsInfo::presentedFrames)> GameWindow::presentedFrames() const {
    auto info = device_->graphicsInfo();
    if (!info) return fail(info.error());
    return info->presentedFrames;
}
bool GameWindow::isKeyDown(int key) const noexcept {
    return device_->input().held(controllerButton(key));
}
bool GameWindow::isKeyPressed(int key) const noexcept {
    return device_->input().down(controllerButton(key));
}
Result<Camera2D> GameWindow::camera() const {
    if (!isOpen()) return fail("Device is not open");
    return device_->camera_;
}
Status GameWindow::setCamera(float x, float y, float zoom) const {
    if (!isOpen()) return fail("Device is not open");
    if (!__builtin_isfinite(x) || !__builtin_isfinite(y) || !__builtin_isfinite(zoom) || zoom <= 0)
        return fail("Invalid window camera");
    device_->camera_ = {x, y, zoom};
    return {};
}
Result<bool> GameWindow::vsync() const { return true; }
Result<bool> GameWindow::fullscreen() const { return true; }
Status GameWindow::setSize(std::uint32_t width, std::uint32_t height) const {
    if (width != screenWidth || height != screenHeight) return fail("Unsupported PlayStation display size");
    return {};
}
Status GameWindow::setTitle(const char*) const { return fail("PlayStation has no window titles"); }
Status GameWindow::setVsync(bool enabled) const {
    if (!enabled) return fail("PlayStation requires vertical sync");
    return {};
}
Status GameWindow::setFullscreen(bool enabled) const {
    if (!enabled) return fail("PlayStation requires fullscreen");
    return {};
}
Status GameWindow::close() const {
    device_->requestQuit();
    return {};
}

}
