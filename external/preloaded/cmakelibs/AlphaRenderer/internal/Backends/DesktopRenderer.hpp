#pragma once

#include "RenderTypes.hpp"

namespace Alpha::Engine::Render {

class DesktopRenderer final {
public:
    explicit DesktopRenderer(const Host&);
    ~DesktopRenderer();

    Status open();
    Status draw(Snapshot&, const std::shared_ptr<const FrameStyle>&);
    GraphicsInfo info() const noexcept;
    GraphicsBackend backend() const noexcept;
    const ShaderLimits& limits() const noexcept;
    bool key(std::size_t index, bool pressed) const noexcept;
#ifdef ALPHA_HAS_VULKAN
    bool suspend() noexcept;
    bool resume() noexcept;
#endif

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}
