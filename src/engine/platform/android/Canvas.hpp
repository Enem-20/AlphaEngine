#pragma once

#include <Alpha/Contracts/Graphics.hpp>
#include <Alpha/Contracts/RenderFrame.hpp>
#include <Alpha/Engine/GameJobs.hpp>

namespace Alpha::Engine::Android {

// One canvas per packed game. The target belongs to the caller, in RGBA_8888
// with stride measured in pixels. No command or frame page survives render().
class Canvas {
    struct Cache;
    std::unique_ptr<Cache> cache_;

  public:
    Canvas();
    ~Canvas();
    [[nodiscard]] Status render(const RenderFrame& frame, std::uint32_t* rgba, int width, int height,
                                int stride, Camera2D camera = {}, unsigned clearRgb = 0,
                                GameJobs* jobs = nullptr) noexcept;
};

}
