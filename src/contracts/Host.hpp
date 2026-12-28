#pragma once

#include <Alpha/Contracts/Asset.hpp>
#include <Alpha/Contracts/GpuProfile.hpp>
#include <Alpha/Contracts/Parallel.hpp>
#include <Alpha/Contracts/Window.hpp>
#include <Alpha/Contracts/Service.hpp>
#include <span>

namespace Alpha::Engine {
class Settings;
class Shared;
namespace detail { struct SettingsService; struct SharedService; }

using Receive = void (*)(void*, const char* bytes, std::size_t size, std::uint64_t version) noexcept;
using ParallelTask = void (*)(void*, std::size_t index) noexcept;

struct JobService {
    using Dispatch = Status (*)(void*, std::size_t, ParallelTask, void*, std::size_t) noexcept;
    void* context{};
    Dispatch dispatch{};
    std::size_t workerCount{1};
    std::size_t (*index)(void*) noexcept{};
    bool (*adaptiveEnabled)(void*) noexcept{};

    std::size_t workerIndex() const noexcept { return index ? index(context) : workerCount; }
    bool adaptive() const noexcept { return adaptiveEnabled && adaptiveEnabled(context); }

    template<class F>
    [[nodiscard]] Status parallelFor(std::size_t count, F&& fn) const noexcept {
        return parallelFor(count, std::forward<F>(fn), detail::defaultGrain(count, workerCount));
    }

    template<class F>
    [[nodiscard]] Status parallelFor(std::size_t count, F&& fn, std::size_t grain) const noexcept {
        static_assert(noexcept(fn(std::size_t{})), "Plugin tasks must be noexcept");
        if (!grain) return fail("JobService::parallelFor requires a positive grain");
        if (!count) return {};
        if (!dispatch) return fail("Missing host dispatcher");
        detail::IndexBatch batch{fn, count, grain};
        auto status = dispatch(context, detail::blockCount(count, grain), [](void* data, std::size_t block) noexcept {
            (*static_cast<decltype(batch)*>(data))(block);
        }, &batch, 1);
        if (!status) return status;
        return std::move(batch.result);
    }
};

struct OverlayQuad {
    WindowId window{};
    float x{}, y{}, width{}, height{};
    float u{}, v{}, du{1}, dv{1};
    std::uint32_t color{0xffffffff};
    const char* texture{};
};

struct RenderFrame;
struct Host {
    void* context;
    void (*log)(void*, const char*) noexcept;
    void (*requestQuit)(void*) noexcept;
    JobService jobs;
    bool (*readResource)(void*, const char* path, Receive, void*) noexcept;
    const char* assetRoot;
    const char* windowTitle;
    std::uint32_t width, height;
    bool headless;
    std::uint64_t (*nextResourceVersion)(void*) noexcept;

    GraphicsOptions graphics;

    void (*reportError)(void*, const char*) noexcept;
    LoadAsset loadAsset = nullptr;
    AssetEpoch assetEpoch = nullptr;
    [[nodiscard]] std::uint64_t resourceRevision() const noexcept {
        return assetEpoch ? assetEpoch(context) : 0;
    }
    AssetReader resources() const noexcept { return {context, loadAsset, assetEpoch}; }
    const detail::WindowService* windowService = nullptr;
    Windows windows() const noexcept { return Windows(windowService); }
    PresentMode presentMode = PresentMode::Fifo;
    const detail::SettingsService* settingsService = nullptr;
    Settings settings() const noexcept;
    std::size_t objectGroupCount = 1;
    const detail::SharedService* sharedService = nullptr;
    Shared shared() const noexcept;
    std::uint32_t msaaSamples = 1;
    const ResourceMemory* resourceMemory = nullptr;
    const AssetSchema* (*assetSchema)(const AssetView*) noexcept = nullptr;
    void (*submitOverlay)(void*, std::span<const OverlayQuad>) noexcept = nullptr;
    std::span<const OverlayQuad> (*overlay)(void*) noexcept = nullptr;
    std::uint64_t sceneRevision{};
    bool (*autoReloadResource)(void*, const char*) noexcept = nullptr;
    const RenderFrame* frame{};
    ServiceReader services{};
#if !ALPHA_PS1
    GpuProfile* gpuProfile{};
#endif
};

struct ResourceAccess {
    AssetReader assets;
    void* context;
    decltype(Host::readResource) readResource;
    decltype(Host::nextResourceVersion) nextResourceVersion;
    decltype(Host::log) log;

    ResourceAccess(const Host& host) noexcept
        : assets(host.resources()), context(host.context), readResource(host.readResource),
          nextResourceVersion(host.nextResourceVersion), log(host.log) {}

    std::uint64_t revision() const noexcept { return assets.revision(); }
};

}
