#include "DesktopRenderer.hpp"
#include "WindowSet.hpp"
#include "MeshBatch.hpp"
#include "BackendChoice.hpp"
#include "opengl/OpenGL.hpp"
#ifdef ALPHA_HAS_VULKAN
#include "vulkan/VulkanBackend.hpp"
#endif

namespace Alpha::Engine::Render {

struct DesktopRenderer::Impl {
    const Host& host;
    GraphicsBackend backend = GraphicsBackend::None;
    ShaderLimits shaderLimits;
    WindowSet windows;
    FrameOutput output;
    BackendChoice<
#ifdef ALPHA_HAS_VULKAN
        VulkanBackend,
#endif
        OpenGL> drivers;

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
        auto status = drivers.open(host, output);
        if (status) refreshCapabilities();
        return status;
    }

    void refreshCapabilities() {
        // Gathering runs on every worker. Avoid locking the driver's stats per object.
        backend = drivers.info().backend;
        shaderLimits = drivers.visit(ShaderLimits{}, [](const auto& driver) { return driver.limits(); });
    }

    float widestTarget(std::span<const WindowView> views, const FrameStyle* style) const {
        float widest = 0;
        auto consider = [&](unsigned width, unsigned height) {
            if (width && height) widest = std::max(widest, float(width) / height);
        };
        for (const auto& view : views) {
            int width{}, height{};
            if (!view.window || !SDL_GetWindowSizeInPixels(view.window, &width, &height) || width < 1 || height < 1)
                return std::numeric_limits<float>::max();
            consider(width, height);
            if (style && style->graph)
                for (const auto& node : style->graph->nodes) {
                    const auto size = node.extent.size(width, height);
                    consider(size[0], size[1]);
                }
        }
        return widest;
    }

    Status draw(Snapshot& scene, const std::shared_ptr<const FrameStyle>& style) {
        return drivers.visit(Status{}, [&](auto& driver) {
            return windows.render(driver, scene, style, [&](auto views) {
                if (!scene.meshes.empty() && !scene.recording)
                    cullMeshes(scene, widestTarget(views, style.get()));
                return driver.publish(scene, views);
            });
        });
    }
};

DesktopRenderer::DesktopRenderer(const Host& host) : impl_(std::make_unique<Impl>(host)) {}
DesktopRenderer::~DesktopRenderer() = default;

void DesktopRenderer::embed(void* opaque, FrameOutput::Publish publish) noexcept {
    impl_->output = {opaque, publish};
    impl_->windows.embed(publish != nullptr);
}

Status DesktopRenderer::open() { return impl_->open(); }

bool DesktopRenderer::reclaimAtlases() noexcept {
    return impl_->drivers.visit(false, [](auto& driver) {
        if constexpr (requires { driver.reclaimAtlases(); }) return driver.reclaimAtlases();
        return false;
    });
}

Status DesktopRenderer::draw(Snapshot& scene, const std::shared_ptr<const FrameStyle>& style) {
    return impl_->draw(scene, style);
}

GraphicsBackend DesktopRenderer::backend() const noexcept { return impl_->backend; }
const ShaderLimits& DesktopRenderer::limits() const noexcept { return impl_->shaderLimits; }

GraphicsInfo DesktopRenderer::info() const noexcept { return impl_->drivers.info(); }
bool DesktopRenderer::usesSpirv() const noexcept { return impl_->drivers.usesSpirv(); }

bool DesktopRenderer::key(std::size_t index, bool pressed) const noexcept {
    return impl_->windows.key(index, pressed);
}

bool DesktopRenderer::suspend() noexcept {
    if (!impl_->drivers.suspend()) return false;
    impl_->backend = GraphicsBackend::None;
    impl_->windows.detach();
    return true;
}

bool DesktopRenderer::resume() noexcept {
    if (auto reopened = impl_->drivers.resume(impl_->host, impl_->output); !reopened) {
        impl_->host.log(impl_->host.context, reopened.error().c_str());
        return false;
    }
    impl_->refreshCapabilities();
    return true;
}

}
