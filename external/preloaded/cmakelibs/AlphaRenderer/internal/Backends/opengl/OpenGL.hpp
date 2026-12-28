#pragma once

#include "../RenderTypes.hpp"
#include <memory>

namespace Alpha::Engine::Render {

class OpenGL final {
public:
    OpenGL();
    ~OpenGL();
    static constexpr bool usesSpirv = false;
    static constexpr bool accepts(GraphicsBackend request) {
        using enum GraphicsBackend;
        return request == GraphicsBackend::OpenGL || request == OpenGL33 || request == OpenGL32 ||
               request == OpenGL30 || request == OpenGL21;
    }
    GraphicsInfo info() const noexcept {
        return {.backend = backend(), .activeMsaaSamples = static_cast<std::uint16_t>(activeMsaaSamples()),
                .presentedFrames = frames_};
    }
    Status publish(Snapshot& snapshot, std::span<const WindowView> views) {
        auto status = snapshot.consume([&](auto items) { return draw(items, views); });
        frames_ = presentedFrames(views.front().id);
        return status;
    }
    OpenGL(const OpenGL&) = delete;
    OpenGL& operator=(const OpenGL&) = delete;

    Status open(const Host& host, FrameOutput output = {});
    ShaderLimits limits() const noexcept;
    SDL_Window* mainWindow() const noexcept;
    Result<SDL_Window*> addWindow(WindowId id, const char* title, std::uint32_t width, std::uint32_t height,
                                  PresentMode mode);
    Status removeWindow(WindowId id);
    Status draw(std::span<Quad> sorted, std::span<const WindowView> views);
    std::uint64_t presentedFrames(WindowId id) const noexcept;
    PresentMode activePresentMode(WindowId id) const noexcept;
    std::uint32_t activeMsaaSamples() const noexcept;
    GraphicsBackend backend() const noexcept;

private:
    std::uint64_t frames_{};
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}
