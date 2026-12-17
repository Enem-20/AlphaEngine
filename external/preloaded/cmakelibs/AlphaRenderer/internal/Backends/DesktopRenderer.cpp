#include "DesktopRenderer.hpp"
#include "WindowSet.hpp"
#include "opengl/OpenGL.hpp"
#ifdef ALPHA_HAS_VULKAN
#include "vulkan/VulkanBackend.hpp"
#endif

namespace Alpha::Engine::Render {

struct DesktopRenderer::Impl {
    const Host& host;
    GraphicsInfo stats;
    ShaderLimits shaderLimits;
    WindowSet windows;
    OpenGL gl;
#ifdef ALPHA_HAS_VULKAN
    VulkanBackend vulkan;
#endif

    explicit Impl(const Host& h) : host(h), windows(h) {}

    Status open() {
        const auto requested = host.graphics.backend;
        if (requested == GraphicsBackend::PlayStation)
            return fail("PlayStation graphics require the PS1 build");
        if (host.headless || requested == GraphicsBackend::None) return {};
        constexpr auto max = std::numeric_limits<int>::max();
        if (!host.width || !host.height || host.width > max || host.height > max)
            return fail("Invalid window size");
        if (!host.windowService) return fail("Missing window service");
        if (requested == GraphicsBackend::Auto || requested == GraphicsBackend::Vulkan) {
#ifdef ALPHA_HAS_VULKAN
            auto result = vulkan.open(host);
            if (result) {
                stats = vulkan.info();
                shaderLimits = vulkan.limits();
                return {};
            }
            if (requested == GraphicsBackend::Vulkan) return result;
            host.log(host.context, result.error().c_str());
            host.log(host.context, "Vulkan unavailable, trying OpenGL");
#else
            if (requested == GraphicsBackend::Vulkan)
                return fail("Vulkan disabled at build time");
#endif
        }
        if (auto status = gl.open(host); !status) return status;
        stats.backend = gl.backend();
        stats.activeMsaaSamples = static_cast<std::uint16_t>(gl.activeMsaaSamples());
        shaderLimits = gl.limits();
        return {};
    }

    Status draw(Snapshot& scene, const std::shared_ptr<const FrameStyle>& style) {
#ifdef ALPHA_HAS_VULKAN
        if (stats.backend == GraphicsBackend::Vulkan)
            return windows.render(vulkan, scene, style, [&](auto views) { return vulkan.publish(scene, views); });
#endif
        return windows.render(gl, scene, style, [&](auto views) {
            auto status = gl.draw(scene.collect(), views);
            stats.presentedFrames = gl.presentedFrames(views.front().id);
            return status;
        });
    }
};

DesktopRenderer::DesktopRenderer(const Host& host) : impl_(std::make_unique<Impl>(host)) {}
DesktopRenderer::~DesktopRenderer() = default;

Status DesktopRenderer::open() { return impl_->open(); }

Status DesktopRenderer::draw(Snapshot& scene, const std::shared_ptr<const FrameStyle>& style) {
    return impl_->draw(scene, style);
}

GraphicsBackend DesktopRenderer::backend() const noexcept { return impl_->stats.backend; }
const ShaderLimits& DesktopRenderer::limits() const noexcept { return impl_->shaderLimits; }

GraphicsInfo DesktopRenderer::info() const noexcept {
#ifdef ALPHA_HAS_VULKAN
    if (backend() == GraphicsBackend::Vulkan) return impl_->vulkan.info();
#endif
    return impl_->stats;
}

bool DesktopRenderer::key(std::size_t index, bool pressed) const noexcept {
    return impl_->windows.key(index, pressed);
}

#ifdef ALPHA_HAS_VULKAN
bool DesktopRenderer::suspend() noexcept {
    if (backend() != GraphicsBackend::Vulkan || !impl_->vulkan.suspendForReload()) return false;
    impl_->windows.detach();
    impl_->stats = {};
    return true;
}

bool DesktopRenderer::resume() noexcept {
    if (auto reopened = impl_->vulkan.open(impl_->host); !reopened) {
        impl_->host.log(impl_->host.context, reopened.error().c_str());
        return false;
    }
    impl_->stats = impl_->vulkan.info();
    impl_->shaderLimits = impl_->vulkan.limits();
    return true;
}
#endif

}
