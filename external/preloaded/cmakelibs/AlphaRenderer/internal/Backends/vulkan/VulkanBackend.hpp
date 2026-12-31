#pragma once

#include "../RenderTypes.hpp"
#include <memory>

namespace Alpha::Engine::Render {

class VulkanBackend final {
public:
    VulkanBackend();
    ~VulkanBackend();
    static constexpr bool usesSpirv = true;
    static constexpr bool accepts(GraphicsBackend request) { return request == GraphicsBackend::Vulkan; }
    VulkanBackend(const VulkanBackend&) = delete;
    VulkanBackend& operator=(const VulkanBackend&) = delete;

    Status open(const Host&, FrameOutput output = {});
    bool suspendForReload() noexcept;
    SDL_Window* mainWindow() const noexcept;
    Result<SDL_Window*> addWindow(WindowId, const char* title, std::uint32_t width, std::uint32_t height,
                                  PresentMode mode = PresentMode::Fifo);
    Status removeWindow(WindowId);
    bool reclaimAtlases() noexcept;
    Status publish(Snapshot&, std::span<const WindowView>);
    std::uint64_t presentedFrames(WindowId) const noexcept;
    PresentMode activePresentMode(WindowId) const noexcept;
    GraphicsInfo info() const noexcept;
    ShaderLimits limits() const noexcept;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}
