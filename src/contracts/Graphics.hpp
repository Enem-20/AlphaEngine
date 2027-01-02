#pragma once

#include <Alpha/Contracts/Result.hpp>
#include <cstddef>
#include <cstdint>
#if __has_include(<string_view>)
#include <string_view>
#endif

namespace Alpha::Engine {

struct Camera2D {
    float x{}, y{}, zoom{1};
    bool operator==(const Camera2D&) const = default;
};

struct PointerState {
    float x{}, y{};
    int drawableWidth{}, drawableHeight{};
    bool down{}, pressed{}, released{}, inside{};
    float pressX{}, pressY{}, releaseX{}, releaseY{};
    bool hasEdgePositions{}, pressInside{}, releaseInside{};
};

enum class PresentMode : std::uint8_t { Fifo, Mailbox, Immediate };

#if __has_include(<string_view>)
constexpr std::string_view presentModeName(PresentMode mode) noexcept {
    switch (mode) {
    case PresentMode::Fifo: return "fifo";
    case PresentMode::Mailbox: return "mailbox";
    case PresentMode::Immediate: return "immediate";
    }
    return "unknown";
}

inline Result<PresentMode> parsePresentMode(std::string_view name) {
    for (auto mode : {PresentMode::Fifo, PresentMode::Mailbox, PresentMode::Immediate})
        if (name == presentModeName(mode)) return mode;
    return fail("Expected fifo, mailbox or immediate");
}
#endif

enum class GraphicsBackend : std::uint32_t { Auto, Vulkan, OpenGL, OpenGL33, OpenGL32, OpenGL30, OpenGL21, None, PlayStation };

constexpr const char* backendName(GraphicsBackend backend) noexcept {
    switch (backend) {
    case GraphicsBackend::Auto: return "auto";
    case GraphicsBackend::Vulkan: return "Vulkan";
    case GraphicsBackend::OpenGL: return "OpenGL";
    case GraphicsBackend::OpenGL33: return "OpenGL 3.3 Core";
    case GraphicsBackend::OpenGL32: return "OpenGL 3.2 Core";
    case GraphicsBackend::OpenGL30: return "OpenGL 3.0";
    case GraphicsBackend::OpenGL21: return "OpenGL 2.1";
    case GraphicsBackend::None: return "headless";
    case GraphicsBackend::PlayStation: return "PlayStation";
    }
    return "unknown";
}

enum class GpuVisibility : std::uint8_t { Auto, Off, On };

struct GraphicsOptions {
    GraphicsBackend backend = GraphicsBackend::Auto;
    bool timelineSemaphore = true;
    bool synchronization2 = true;
    bool bindlessTextures = true;
#if !ALPHA_PS1 && !ALPHA_MEGADRIVE
    GpuVisibility gpuVisibility{GpuVisibility::Auto};
    std::uint32_t textureBudgetMiB{};
#endif
};

#if __has_include(<string_view>)
[[nodiscard]] inline Result<GraphicsOptions> parseGraphics(std::string_view name) {
    using enum GraphicsBackend;
    if (name == "auto") return GraphicsOptions{};
#if ALPHA_PS1
    if (name == "ps1") return GraphicsOptions{PlayStation, false, false, false};
#endif
    if (name == "vulkan") return GraphicsOptions{Vulkan};
    if (name == "vk10") {
        GraphicsOptions options{Vulkan, false, false, false};
#if !ALPHA_PS1 && !ALPHA_MEGADRIVE
        options.gpuVisibility = GpuVisibility::Off;
#endif
        return options;
    }
    if (name == "opengl") return GraphicsOptions{OpenGL};
    if (name == "gl33") return GraphicsOptions{OpenGL33};
    if (name == "gl32") return GraphicsOptions{OpenGL32};
    if (name == "gl30") return GraphicsOptions{OpenGL30};
    if (name == "gl21") return GraphicsOptions{OpenGL21};
    return fail("Expected auto, vulkan, vk10, opengl, gl33, gl32, gl30 or gl21");
}
#endif

struct GraphicsInfo {
    GraphicsBackend backend = GraphicsBackend::None;
    bool timelineSemaphore = false;
    bool synchronization2 = false;
    std::uint16_t activeMsaaSamples = 1;
#if ALPHA_PS1
    unsigned long long presentedFrames = 0;
#else
    std::uint64_t presentedFrames = 0;
#endif
    std::uint32_t peakRecordingWorkers = 0;
    std::uint32_t peakCommandBuffers = 0;
};
static_assert(offsetof(GraphicsInfo, presentedFrames) == 8 && sizeof(GraphicsInfo) == 24);

struct GameCapabilities {
    GraphicsInfo graphics{};
    unsigned workers{};
    bool multipleWindows{};
    bool programmableShaders{};
    bool moduleHotReload{};
    bool lua{};
    bool hardwareProjection{};
    bool nativeGeometry{};
};

}
