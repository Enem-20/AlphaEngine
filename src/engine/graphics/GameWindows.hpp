#pragma once

#include <Alpha/Contracts/Graphics.hpp>
#if !ALPHA_PS1
#include <Alpha/Contracts/Window.hpp>
#endif

namespace Alpha::Engine {

class GameDevice;

#if ALPHA_PS1
class GameWindow {
    friend class GameWindows;
    GameDevice* device_;
    explicit GameWindow(GameDevice& device) noexcept : device_(&device) {}
public:
    std::uint32_t id() const noexcept;
    bool isOpen() const noexcept;
    bool isFocused() const noexcept { return isOpen(); }
    bool isKeyDown(int key) const noexcept;
    bool isKeyPressed(int key) const noexcept;
    [[nodiscard]] Result<std::uint32_t> width() const;
    [[nodiscard]] Result<std::uint32_t> height() const;
    [[nodiscard]] Result<decltype(GraphicsInfo::presentedFrames)> presentedFrames() const;
    [[nodiscard]] Result<Camera2D> camera() const;
    [[nodiscard]] Result<PointerState> pointer() const { return fail("No pointer device connected"); }
    [[nodiscard]] Result<bool> vsync() const;
    [[nodiscard]] Result<bool> fullscreen() const;
    [[nodiscard]] Result<bool> isFullscreen() const { return fullscreen(); }
#if __has_include(<string_view>)
    [[nodiscard]] Result<std::string> title() const { return fail("PlayStation has no window titles"); }
    [[nodiscard]] Result<std::string_view> presentMode() const { return presentModeName(PresentMode::Fifo); }
    [[nodiscard]] Result<std::string_view> activePresentMode() const { return presentMode(); }
    [[nodiscard]] Status setPresentMode(std::string_view mode) const {
        if (mode != presentModeName(PresentMode::Fifo)) return fail("PlayStation requires FIFO presentation");
        return {};
    }
    [[nodiscard]] Status setTitle(std::string_view) const { return fail("PlayStation has no window titles"); }
#endif
    [[nodiscard]] Status setCamera(float x, float y, float zoom = 1) const;
    [[nodiscard]] Status setSize(std::uint32_t width, std::uint32_t height) const;
    [[nodiscard]] Status setTitle(const char* title) const;
    [[nodiscard]] Status setVsync(bool enabled) const;
    [[nodiscard]] Status setFullscreen(bool enabled) const;
    [[nodiscard]] Status close() const;
};
using Window = GameWindow;
#else
using GameWindow = Window;
#endif

class GameWindows {
    GameDevice* device_{};
#if !ALPHA_PS1
    Windows service() const noexcept;
#endif
public:
    GameWindows() noexcept = default;
    explicit GameWindows(GameDevice& device) noexcept : device_(&device) {}
    std::size_t count() const noexcept;
    [[nodiscard]] Result<GameWindow> main() const;
    [[nodiscard]] Result<GameWindow> focused() const;
    [[nodiscard]] Result<GameWindow> get(std::uint32_t id) const;
    [[nodiscard]] Result<GameWindow> create(const char* title, std::uint32_t width, std::uint32_t height) const;
#if __has_include(<string_view>)
    [[nodiscard]] Result<GameWindow> create(std::string_view title, std::uint32_t width, std::uint32_t height) const {
#if ALPHA_PS1
        return create(title.data(), width, height);
#else
        return service().create(title, width, height);
#endif
    }
#endif
};
#if ALPHA_PS1
using Windows = GameWindows;
#endif

}
