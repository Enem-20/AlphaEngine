#pragma once

#include "../RenderTypes.hpp"
#include <memory>

namespace Alpha::Engine::Render {

class OpenGL final {
public:
    OpenGL();
    ~OpenGL();
    OpenGL(const OpenGL&) = delete;
    OpenGL& operator=(const OpenGL&) = delete;

    Status open(const Host& host);
    ShaderLimits limits() const noexcept;
    SDL_Window* mainWindow() const noexcept;
    Result<SDL_Window*> addWindow(WindowId id, const char* title, std::uint32_t width, std::uint32_t height,
                                  PresentMode mode);
    Status removeWindow(WindowId id);
    Status draw(std::span<const Quad> sorted, std::span<const WindowView> views);
    std::uint64_t presentedFrames(WindowId id) const noexcept;
    PresentMode activePresentMode(WindowId id) const noexcept;
    std::uint32_t activeMsaaSamples() const noexcept;
    GraphicsBackend backend() const noexcept;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}
