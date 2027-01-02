#include "VulkanBackend.hpp"
#include "../TextureIndexing.hpp"
#include "DriverSelection.hpp"
#include "VulkanCalls.hpp"
#include "VulkanFrames.hpp"
#include "../RendererLogger.hpp"
#include "../OverlayFills.hpp"

#include <Alpha/ResolverCore/ResolverCore.hpp>
#include <Vulkan/VulkanResourceLoader.hpp>
#define SDL_MAIN_HANDLED
#include <SDL3/SDL_main.h>
#include <SDL3/SDL_loadso.h>
#include <SDL3/SDL_thread.h>
#include <SDL3/SDL_video.h>
#include <SDL3/SDL_vulkan.h>
#include <chrono>
#include <condition_variable>
#include <map>
#include <mutex>

namespace Alpha::Engine::Render {
namespace {

using Loader = std::unique_ptr<SDL_SharedObject, decltype(&SDL_UnloadObject)>;

Result<Loader> loadVulkan() {
#if defined(_WIN32)
    constexpr auto name = "vulkan-1.dll";
#elif defined(__APPLE__)
    constexpr auto name = "libvulkan.1.dylib";
#else
    constexpr auto name = "libvulkan.so.1";
#endif
    Loader library(SDL_LoadObject(name), SDL_UnloadObject);
    if (!library) return fail(SDL_GetError());
#define ALPHA_LOAD(symbol) \
    symbol = reinterpret_cast<PFN_##symbol>(SDL_LoadFunction(library.get(), #symbol)); \
    if (!symbol) return fail(SDL_GetError());
    ALPHA_VULKAN_FUNCTIONS(ALPHA_LOAD)
#undef ALPHA_LOAD
    return library;
}

Result<VkExtent2D> windowSize(SDL_Window* window, bool embedded) {
    if (!embedded && (SDL_GetWindowFlags(window) & SDL_WINDOW_MINIMIZED)) return {};
    int w{}, h{};
    auto size = embedded ? SDL_GetWindowSize : SDL_GetWindowSizeInPixels;
    if (!size(window, &w, &h)) return fail(SDL_GetError());
    return VkExtent2D{static_cast<std::uint32_t>(std::max(w, 0)), static_cast<std::uint32_t>(std::max(h, 0))};
}

struct Output {
    VkInstance owner{};
    SDL_Window* window{};
    VkSurfaceKHR surface{};
    VkExtent2D size{};
    WindowView view{};
    std::uint64_t presented{};
    PresentMode activeMode = PresentMode::Fifo;

    std::unique_ptr<VulkanFrames> frames;
    std::vector<Quad> scratch;

    Output() = default;
    Output(const Output&) = delete;
    Output& operator=(const Output&) = delete;

    Status open(VkInstance instance, const char* title, std::uint32_t width, std::uint32_t height,
                PresentMode mode, bool embedded) {
        owner = instance;
        if (embedded) {
            width = std::min(width, FrameOutput::maxWidth);
            height = std::min(height, FrameOutput::maxHeight);
        }
        window = SDL_CreateWindow(title, static_cast<int>(width), static_cast<int>(height),
                                  (embedded ? SDL_WINDOW_HIDDEN : SDL_WINDOW_VULKAN) | SDL_WINDOW_RESIZABLE);
        if (!window) return fail(SDL_GetError());
        if (!embedded) {
            VkSurfaceKHR created{};
            if (!SDL_Vulkan_CreateSurface(window, owner, nullptr, &created)) return fail(SDL_GetError());
            surface = created;
        }
        auto extent = windowSize(window, embedded);
        if (!extent) return std::unexpected(std::move(extent).error());
        size = *extent;
        view.presentMode = mode;
        return {};
    }

    Status attach(const Host& host, const VulkanDevice& gpu, VkDescriptorSetLayout layout, FrameOutput output = {}) {
        auto candidate = std::make_unique<VulkanFrames>(host.jobs, host.msaaSamples, gpu, surface, layout, output);
        if (auto status = candidate->init(size, view.presentMode); !status) return status;
        frames = std::move(candidate);
        return {};
    }

    ~Output() {
        frames.reset();
        if (surface) SDL_Vulkan_DestroySurface(owner, surface, nullptr);
        if (window) SDL_DestroyWindow(window);
    }
};

}

struct VulkanBackend::Impl {
    const Host& host;
    Loader loader;
    std::shared_ptr<const VkInstance> instance;
    FrameOutput embedded;
    Output primary;
    std::map<WindowId, std::unique_ptr<Output>> additional;
    Snapshot pending;
    OverlayFills fills;
    GpuProfile::Request profile;
    std::vector<Output*> views;
    SDL_Thread* thread{};
    std::mutex mutex;
    std::condition_variable changed;
    GraphicsInfo stats;
    ShaderLimits shaderLimits{0, 0};
    enum class Task { Idle, Draw, Attach, Detach };
    Task task = Task::Idle;
    Output* changing{};
    Status changeStatus;
    bool started{}, closing{}, finished{};
    bool exclusiveWsi{};
    Status threadStatus;

    Impl(const Host& h, Loader library) : host(h), loader(std::move(library)), pending(h.jobs.workerCount) {}

    template<class Predicate>
    void wait(std::unique_lock<std::mutex>& lock, Predicate done) {
#ifdef _WIN32
        while (!changed.wait_for(lock, std::chrono::milliseconds(4), done)) {
            lock.unlock();
            SDL_PumpEvents();
            lock.lock();
        }
#else
        changed.wait(lock, done);
#endif
    }

    Status start(vulkan::DriverSelection& drivers) {
        Alpha::DependencyResolver scope;
        auto loaded = drivers.load([&] { return Alpha::VulkanResourceLoader::loadInstance(scope); });
        if (!loaded) return loaded;
        struct Inputs {
            [[=Alpha::inject]] std::shared_ptr<const VkInstance> instance;
        } inputs;
        if (auto report = scope.resolve(inputs); !report) return fail(report.issues.front().message);
        instance = std::move(inputs.instance);
        if (!instance || !*instance) return fail("AlphaRenderer Vulkan instance unavailable");
        if (auto status = primary.open(*instance, host.windowTitle, host.width, host.height,
                                       host.presentMode, embedded.publish != nullptr); !status)
            return status;
        thread = SDL_CreateThread(threadMain, "AlphaVulkan", this);
        if (!thread) return fail(SDL_GetError());
        std::unique_lock lock(mutex);
        wait(lock, [&] { return started || finished; });
        return threadStatus;
    }

    ~Impl() {
        if (!thread) return;
        std::unique_lock lock(mutex);
        closing = true;
        changed.notify_one();
        wait(lock, [&] { return finished; });
        lock.unlock();
        SDL_WaitThread(thread, nullptr);
    }

    Status recordFrame(Textures& textures, std::span<Quad> sorted) {
        Output* first = nullptr;
        vulkan::TextureView textureView{0, 0};
        for (auto* output : views) {
            auto status = output->frames->acquire(output->size, output->view.presentMode, output->view.style.get());
            if (!status)
                return status;
            if (output->frames->ready()) {
                if (!first) first = output;
                textureView.height = std::max(textureView.height, output->size.height);
                textureView.zoom = std::max(textureView.zoom, std::abs(output->view.camera.zoom));
            }
        }
        if (!first) return {};
        fills.batch(sorted);
        // A scene pass may replace every draw's albedo with one graph
        // attachment. Its single-sampler layout wins over the asset table.
        const bool replaceAlbedo = textures.bindlessTextures() && std::ranges::any_of(views, [](const Output* output) {
            return TextureIndexing::overridesAlbedo(output->view.style.get());
        });
        auto batch = textures.prepare(sorted, !replaceAlbedo, textureView);
        if (!batch) return std::unexpected(std::move(batch).error());
        const bool single = views.size() == 1;
        if (single) first->view.projectInPlace(sorted);
        const auto record = [&](std::size_t index) noexcept -> Status {
            auto& output = *views[index];
            if (!output.frames->ready()) return {};
            const auto quads = single ? std::span<const Quad>(sorted) : output.view.project(sorted, output.scratch);
            return output.frames->record(output.view.id, quads, *batch, &output == first,
                                         output.view.style.get(), &output == &primary ? profile : GpuProfile::Request{});
        };
        return single ? record(0) : host.jobs.parallelFor(views.size(), record, 1);
    }

    void releaseTask() {
        task = Task::Idle;
        changed.notify_one();
    }

    void releaseSnapshot() {
        views.clear();
        releaseTask();
    }

    void updateStats(std::span<Output* const> targets) {
        for (auto* output : targets) {
            const auto info = output->frames->info();
            output->presented = info.presentedFrames;
            output->activeMode = output->frames->activePresentMode();
            stats.peakRecordingWorkers = std::max(stats.peakRecordingWorkers, info.peakRecordingWorkers);
            stats.peakCommandBuffers = std::max(stats.peakCommandBuffers, info.peakCommandBuffers);
        }
        stats.presentedFrames = primary.presented;
        stats.activeMsaaSamples = primary.frames->info().activeMsaaSamples;
    }

    void sampleMemory(const Textures& textures) {
        auto usage = textures.memory();
        usage.targets += primary.frames->targetBytes();
        for (const auto& [_, output] : additional)
            if (output->frames) usage.targets += output->frames->targetBytes();
        profile.publishMemory(usage);
    }

    Status draw(Textures& textures, std::unique_lock<std::mutex>& lock) {
        auto recorded = pending.consume([&](auto items) { return recordFrame(textures, items); });
        if (!recorded) return recorded;

        // After recording, the frame slot owns all GPU resources through
        // completion. A single immediate window can return the CPU snapshot
        // while submitting, without another queued snapshot or GPU slot.
        if (!embedded.publish && !profile && views.size() == 1 &&
            primary.frames->activePresentMode() == PresentMode::Immediate) {
            // publish() may now replace views, profile, and pending. The
            // primary output lives until the render thread has exited.
            lock.lock();
            releaseSnapshot();
            lock.unlock();
            if (auto status = primary.frames->present(); !status) return status;
            lock.lock();
            Output* const target = &primary;
            updateStats({&target, 1});
            return {};
        }
        for (auto* output : views) {
            if (auto status = output->frames->present(); !status) return status;
        }
        if (profile.sampleMemory) sampleMemory(textures);
        lock.lock();
        updateStats(views);
        releaseSnapshot();
        return {};
    }

    Status loop(const VulkanDevice& gpu, Textures& textures) {
        std::unique_lock lock(mutex);
        stats = primary.frames->info();
        primary.activeMode = primary.frames->activePresentMode();
        started = true;
        changed.notify_one();
        for (;;) {
            changed.wait(lock, [&] { return closing || task != Task::Idle; });
            if (task == Task::Idle) return {};
            lock.unlock();
            if (task == Task::Draw) {
                if (auto status = draw(textures, lock); !status) return status;
                continue;
            }
            if (task == Task::Attach) {
                changeStatus = changing->attach(host, gpu, textures.layout());
            } else {
                changing->frames.reset();
                changeStatus = {};
            }
            lock.lock();
            if (task == Task::Attach && changeStatus) {
                changing->activeMode = changing->frames->activePresentMode();
            }
            releaseTask();
        }
    }

    Status run() {
        VulkanDevice gpu;
        if (auto status = gpu.init(*instance, primary.surface, host.graphics); !status) return status;
        VkPhysicalDeviceProperties props{};
        vkGetPhysicalDeviceProperties(gpu.physical, &props);
        exclusiveWsi = !embedded.publish && props.vendorID == 0x10de;
        Textures textures(gpu);
        if (auto status = textures.init(); !status) return status;
        shaderLimits = textures.limits();
        if (auto status = primary.attach(host, gpu, textures.layout(), embedded); !status) return status;
        auto result = loop(gpu, textures);
        for (auto& [id, output] : additional) output->frames.reset();
        primary.frames.reset();
        return result;
    }

    static int SDLCALL threadMain(void* context) noexcept {
        auto& self = *static_cast<Impl*>(context);
        RendererLogScope logging(&self.host);
        auto result = self.run();
        std::lock_guard lock(self.mutex);
        self.threadStatus = std::move(result);
        self.finished = true;
        self.changed.notify_one();
        return 0;
    }

    Status change(std::unique_lock<std::mutex>& lock, Task action, Output& output) {
        wait(lock, [&] { return task == Task::Idle || finished; });
        if (finished) return threadStatus;
        changing = &output;
        task = action;
        changed.notify_one();
        wait(lock, [&] { return task == Task::Idle || finished; });
        changing = nullptr;
        if (finished) return threadStatus;
        return std::move(changeStatus);
    }

    Status publish(Snapshot& scene, std::span<const WindowView> windows) {
        std::unique_lock lock(mutex);
        wait(lock, [&] { return task == Task::Idle || finished; });
        if (finished) return threadStatus;
        if (windows.empty()) return fail("Missing primary Vulkan window");
        views.clear();
        for (const auto& view : windows) {
            auto* output = &primary;
            if (!views.empty()) {
                auto it = additional.find(view.id);
                if (it == additional.end()) return fail("Unknown Vulkan window");
                output = it->second.get();
            }
            if (view.window != output->window) return fail("Vulkan window ID mismatch");
            auto size = windowSize(output->window, embedded.publish != nullptr);
            if (!size) return std::unexpected(std::move(size).error());
            output->view = view;
            output->size = *size;
            views.push_back(output);
        }
        std::swap(scene, pending);
        profile = GpuProfile::request(host.gpuProfile);
        task = Task::Draw;
        changed.notify_one();
        if (embedded.publish) {
            wait(lock, [&] { return task == Task::Idle || finished; });
            if (finished) return threadStatus;
        }
        return {};
    }
};

VulkanBackend::VulkanBackend() = default;

Status VulkanBackend::open(const Host& host, FrameOutput output) {
    RendererLogScope logging(&host);
    SDL_SetMainReady();
    return vulkan::DriverSelection::open([&](auto& drivers) -> Status {
        auto loader = loadVulkan();
        if (!loader) return std::unexpected(std::move(loader).error());
        auto candidate = std::make_unique<Impl>(host, std::move(*loader));
        candidate->embedded = output;
        if (auto status = candidate->start(drivers); !status) return status;
        impl_ = std::move(candidate);
        return {};
    });
}

VulkanBackend::~VulkanBackend() = default;

bool VulkanBackend::suspendForReload() noexcept {
    if (!impl_ || !impl_->exclusiveWsi) return false;
    const char* video = SDL_GetCurrentVideoDriver();
    if (!video || std::string_view(video) != "wayland") return false;
    impl_.reset();
    return true;
}

ShaderLimits VulkanBackend::limits() const noexcept {
    return impl_ ? impl_->shaderLimits : ShaderLimits{0, 0};
}

SDL_Window* VulkanBackend::mainWindow() const noexcept { return impl_->primary.window; }

Result<SDL_Window*> VulkanBackend::addWindow(WindowId id, const char* title,
                                             std::uint32_t width, std::uint32_t height, PresentMode mode) {
    auto output = std::make_unique<Output>();
    if (auto status = output->open(*impl_->instance, title, width, height, mode, impl_->embedded.publish != nullptr); !status)
        return std::unexpected(std::move(status).error());
    std::unique_lock lock(impl_->mutex);
    if (impl_->additional.contains(id)) return fail("Duplicate Vulkan window ID");
    if (auto status = impl_->change(lock, Impl::Task::Attach, *output); !status)
        return std::unexpected(std::move(status).error());
    auto* window = output->window;
    impl_->additional.emplace(id, std::move(output));
    return window;
}

Status VulkanBackend::removeWindow(WindowId id) {
    std::unique_lock lock(impl_->mutex);
    auto it = impl_->additional.find(id);
    if (it == impl_->additional.end()) return fail("Unknown Vulkan window");
    if (auto status = impl_->change(lock, Impl::Task::Detach, *it->second); !status) return status;
    auto output = std::move(it->second);
    impl_->additional.erase(it);
    lock.unlock();
    return {};
}

bool VulkanBackend::reclaimAtlases() noexcept {
    // Only the producer releases CPU pages. Synchronize with the recording
    // thread before letting FrameOverlay reuse the last page's storage.
    std::unique_lock lock(impl_->mutex, std::try_to_lock);
    if (!lock || impl_->task != Impl::Task::Idle) return false;
    impl_->pending.frameAtlases.clear();
    return true;
}

Status VulkanBackend::publish(Snapshot& frame, std::span<const WindowView> views) {
    RendererLogScope logging(&impl_->host);
    return impl_->publish(frame, views);
}

std::uint64_t VulkanBackend::presentedFrames(WindowId id) const noexcept {
    std::lock_guard lock(impl_->mutex);
    if (id == impl_->primary.view.id) return impl_->primary.presented;
    auto it = impl_->additional.find(id);
    return it == impl_->additional.end() ? 0 : it->second->presented;
}

PresentMode VulkanBackend::activePresentMode(WindowId id) const noexcept {
    std::lock_guard lock(impl_->mutex);
    if (id == impl_->primary.view.id) return impl_->primary.activeMode;
    auto it = impl_->additional.find(id);
    return it == impl_->additional.end() ? PresentMode::Fifo : it->second->activeMode;
}

GraphicsInfo VulkanBackend::info() const noexcept {
    std::lock_guard lock(impl_->mutex);
    return impl_->stats;
}

}
