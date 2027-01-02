#include "VulkanFrames.hpp"
#include "EmbeddedFrame.hpp"
#include "GpuTimer.hpp"
#include <chrono>
#include <bit>
#include "Record.hpp"
#include "WindowCommands.hpp"
#include "WindowPass.hpp"
#include "VulkanCheck.hpp"

namespace Alpha::Engine::Render {
namespace {

struct Commands {
    VkDevice device;
    VkCommandPool pool{};
    std::vector<VkCommandBuffer> buffers;
    std::size_t used{};

    explicit Commands(VkDevice dev) : device(dev) {}
    ~Commands() { vkDestroyCommandPool(device, pool, nullptr); }
    Commands(const Commands&) = delete;
    Commands& operator=(const Commands&) = delete;

    Status init(std::uint32_t family) {
        const VkCommandPoolCreateInfo create{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO, nullptr,
            VK_COMMAND_POOL_CREATE_TRANSIENT_BIT, family};
        return createHandle(pool, "Create command pool", vkCreateCommandPool, device, &create);
    }

    Status reset() {
        if (!used) return {};
        if (auto status = check(vkResetCommandPool(device, pool, 0), "Reset command pool"); !status)
            return status;
        used = 0;
        return {};
    }

    Result<VkCommandBuffer> take(VkCommandBufferLevel level) {
        if (used == buffers.size()) {
            const VkCommandBufferAllocateInfo alloc{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO,
                nullptr, pool, level, 1};
            VkCommandBuffer buffer{};
            auto status = check(vkAllocateCommandBuffers(device, &alloc, &buffer), "Allocate command buffer");
            if (!status) return std::unexpected(std::move(status).error());
            buffers.push_back(buffer);
        }
        return buffers[used++];
    }
};

}

struct VulkanFrames::Frame {
    std::shared_ptr<const TextureBatch> textures;
    Pipeline::Batch programs, depthPrograms, overlayPrograms;
    Fullscreen::Batch effects;
    struct Scene {
        GraphTargets::View view;
        const Pipeline* pipeline;
        const Pipeline::Batch* variants;
        std::size_t first, count;
        bool depth;
    };
    struct Job { std::size_t scene, first, end; };
    std::vector<Scene> scenes;
    std::vector<Job> jobs;
    std::vector<Pipeline::DrawRange> colorRanges, depthRanges;
    vulkan::SpriteStream sprites;
    vulkan::Visibility visibility;
    vulkan::GpuTimer timer;
    Commands primary;
    vulkan::WindowCommands cached;
    std::vector<std::unique_ptr<Commands>> pools;
    std::vector<unsigned char> recordingWorkers;
    std::vector<VkCommandBuffer> secondary;
    VkCommandBuffer command{};
    VkSemaphore acquired{};
    VkFence fence{};
    std::uint64_t completion{};

    Frame(const VulkanDevice& gpu, std::size_t count)
        : sprites(gpu.device, gpu.gpuVisibility != GpuVisibility::Off), visibility(gpu), primary(gpu.device),
          pools(count), recordingWorkers(count) {}

    Status init(const VulkanDevice& gpu, bool timeline, bool acquire) {
        if (auto status = primary.init(gpu.family); !status) return status;
        if (acquire) {
            const VkSemaphoreCreateInfo create{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO, nullptr, 0};
            auto status = createHandle(acquired, "Create acquire semaphore", vkCreateSemaphore, gpu.device, &create);
            if (!status) return status;
        }
        if (!timeline) {
            const VkFenceCreateInfo info{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO, nullptr, 0};
            return createHandle(fence, "Create frame fence", vkCreateFence, gpu.device, &info);
        }
        return {};
    }

    ~Frame() {
        vkDestroyFence(primary.device, fence, nullptr);
        vkDestroySemaphore(primary.device, acquired, nullptr);
    }

    Status recordSecondary(const VulkanDevice& gpu, const JobService& service, const DrawSource& source) {
        const auto runs = sprites.draws().runs();
        const auto count = jobs.size();
        secondary.assign(count, VK_NULL_HANDLE);
        const auto lanes = std::min(count, pools.size());
        if (count && !lanes) return fail("No Vulkan recording workers");
        std::ranges::fill(recordingWorkers, 0);
        const auto recordLane = [&](std::size_t lane) noexcept -> Status {
            const auto worker = service.workerIndex();
            if (worker >= recordingWorkers.size()) return fail("Invalid Vulkan worker index");
            recordingWorkers[worker] = 1;
            auto& pool = pools[lane];
            if (!pool) {
                auto candidate = std::make_unique<Commands>(gpu.device);
                if (auto status = candidate->init(gpu.family); !status) return status;
                pool = std::move(candidate);
            }
            for (auto index = lane; index < count; index += lanes) {
                auto cmd = pool->take(VK_COMMAND_BUFFER_LEVEL_SECONDARY);
                if (!cmd) return std::unexpected(std::move(cmd).error());
                const auto [scene, first, end] = jobs[index];
                const auto& pass = scenes[scene];
                auto status = recordBatch(*cmd, *pass.pipeline, pass.view, *pass.variants, source,
                                          runs.subspan(first, end - first), timer.job(index));
                if (!status) return status;
                secondary[index] = *cmd;
            }
            return {};
        };
        if (auto status = service.parallelFor(lanes, recordLane, 1); !status) return status;
        if (std::ranges::contains(secondary, VK_NULL_HANDLE)) return fail("Incomplete command recording");
        return {};
    }

    Status reuse(const VulkanDevice& gpu, VkSemaphore timeline) {
        if (completion) {
            if (timeline) {
                const VkSemaphoreWaitInfoKHR wait{VK_STRUCTURE_TYPE_SEMAPHORE_WAIT_INFO_KHR, nullptr,
                    0, 1, &timeline, &completion};
                const auto result = gpu.waitSemaphores(gpu.device, &wait, UINT64_MAX);
                if (auto status = check(result, "Wait for frame timeline"); !status) return status;
            } else {
                const auto result = vkWaitForFences(gpu.device, 1, &fence, VK_TRUE, UINT64_MAX);
                if (auto status = check(result, "Wait for frame fence"); !status) return status;
                if (auto status = check(vkResetFences(gpu.device, 1, &fence), "Reset frame fence"); !status)
                    return status;
            }
            completion = 0;
            textures.reset();
            programs.retained.clear();
            depthPrograms.retained.clear();
            overlayPrograms.retained.clear();
            effects.clear();
        }
        // Primary buffers may be reusable. Decide after preparing this frame.
        for (auto& pool : pools) {
            if (!pool) continue;
            if (auto status = pool->reset(); !status) return status;
        }
        return {};
    }
};

VulkanFrames::VulkanFrames(const JobService& jobs, const std::uint32_t& msaaSamples, const VulkanDevice& gpu, VkSurfaceKHR surface,
                           VkDescriptorSetLayout layout, FrameOutput output)
    : jobs_(jobs), msaaSamples_(msaaSamples), gpu_(gpu), display_(gpu, surface, output), textureLayout_(layout) {}

Status VulkanFrames::init(VkExtent2D size, PresentMode mode) {
    if (auto status = display_.checkSupport(); !status) return status;
    if (gpu_.waitSemaphores) {
        const VkSemaphoreTypeCreateInfoKHR type{VK_STRUCTURE_TYPE_SEMAPHORE_TYPE_CREATE_INFO_KHR,
            nullptr, VK_SEMAPHORE_TYPE_TIMELINE_KHR, 0};
        const VkSemaphoreCreateInfo create{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO, &type, 0};
        VkSemaphore handle{};
        if (vkCreateSemaphore(gpu_.device, &create, nullptr, &handle) == VK_SUCCESS) timeline_ = handle;
    }
    info_.timelineSemaphore = timeline_ != VK_NULL_HANDLE;
    info_.synchronization2 = gpu_.submit2 != nullptr;
    for (auto& frame : activeFrames()) {
        frame = std::make_unique<Frame>(gpu_, jobs_.workerCount);
        if (auto status = frame->init(gpu_, info_.timelineSemaphore, !display_.embedded); !status) return status;
    }
    return resize(size, mode, nullptr);
}

VkDeviceSize VulkanFrames::targetBytes() const noexcept {
    VkDeviceSize result{};
    for (const auto& frame : frames_) if (frame) result += frame->visibility.bytes();
    if (graph_) result += graph_->targetBytes();
    if (post_) result += post_->targetBytes();
    for (const auto& target : targets_) result += target.depth.bytes + target.color.bytes;
    for (const auto& pass : outputs_) if (pass) result += pass->targetBytes();
    return result;
}

VulkanFrames::~VulkanFrames() {
    vkDeviceWaitIdle(gpu_.device);
    clearTargets();
    vkDestroySemaphore(gpu_.device, timeline_, nullptr);
}

void VulkanFrames::clearTargets() noexcept {
    for (auto& frame : frames_) if (frame) frame->cached.clear();
    for (auto& target : targets_) {
        vkDestroyFramebuffer(gpu_.device, target.framebuffer, nullptr);
        target.depth.destroy(gpu_.device);
        target.color.destroy(gpu_.device);
    }
    targets_.clear();
    for (auto& pass : outputs_) if (pass) pass->clearTargets();
    post_.reset();
    graph_.reset();
}

Result<vulkan::WindowPass*> VulkanFrames::outputPass(bool depth) {
    auto& pass = outputs_[depth];
    if (!pass) {
        auto candidate = std::make_unique<vulkan::WindowPass>(gpu_, display_.extent, display_.format,
            depth ? depthFormat_ : VK_FORMAT_UNDEFINED, display_.views.size());
        if (auto status = candidate->init(textureLayout_, display_.embedded != nullptr); !status)
            return std::unexpected(std::move(status).error());
        pass = std::move(candidate);
    }
    return pass.get();
}

Status VulkanFrames::selectAttachments(bool effects, bool hdr) {
    const auto supported = [&](VkFormat format, VkImageUsageFlags usage) -> Result<VkSampleCountFlags> {
        VkImageFormatProperties properties{};
        const auto result = vkGetPhysicalDeviceImageFormatProperties(gpu_.physical, format,
            VK_IMAGE_TYPE_2D, VK_IMAGE_TILING_OPTIMAL, usage, 0, &properties);
        if (result == VK_ERROR_FORMAT_NOT_SUPPORTED) return 0u;
        if (auto status = check(result, "Query attachment sample counts"); !status)
            return std::unexpected(std::move(status).error());
        if (display_.extent.width > properties.maxExtent.width || display_.extent.height > properties.maxExtent.height)
            return 0u;
        return properties.sampleCounts;
    };

    colorFormat_ = display_.format;
    if (effects) {
        colorFormat_ = VK_FORMAT_UNDEFINED;
        constexpr auto features = VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT |
                                  VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BLEND_BIT;
        constexpr auto usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
        for (auto format : {VK_FORMAT_R16G16B16A16_SFLOAT, VK_FORMAT_R8G8B8A8_UNORM, VK_FORMAT_B8G8R8A8_UNORM}) {
            if (!hdr && format == VK_FORMAT_R16G16B16A16_SFLOAT) continue;
            VkFormatProperties props{};
            vkGetPhysicalDeviceFormatProperties(gpu_.physical, format, &props);
            if ((props.optimalTilingFeatures & features) != features) continue;
            auto counts = supported(format, usage);
            if (!counts) return std::unexpected(std::move(counts).error());
            if (*counts & VK_SAMPLE_COUNT_1_BIT) {
                colorFormat_ = format;
                break;
            }
        }
        if (colorFormat_ == VK_FORMAT_UNDEFINED) return fail("No filterable Vulkan post-process attachment");
    }

    VkSampleCountFlags allowed = VK_SAMPLE_COUNT_1_BIT, stencilCounts = VK_SAMPLE_COUNT_1_BIT;
    if (msaaSamples_ > 1) {
        auto color = supported(colorFormat_, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT);
        if (!color) return std::unexpected(std::move(color).error());
        VkPhysicalDeviceProperties properties{};
        vkGetPhysicalDeviceProperties(gpu_.physical, &properties);
        const auto& limits = properties.limits;
        stencilCounts = limits.framebufferStencilSampleCounts;
        const auto maximum = std::bit_floor(std::min(msaaSamples_, 64u));
        allowed |= *color & limits.framebufferColorSampleCounts & limits.framebufferDepthSampleCounts &
                   (2 * maximum - 1);
    }
    VkSampleCountFlags best{};
    auto chooseDepth = [&](std::span<const VkFormat> formats, VkSampleCountFlags mask) -> Status {
        for (auto format : formats) {
            auto depth = supported(format, VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT);
            if (!depth) return std::unexpected(std::move(depth).error());
            const auto count = std::bit_floor(mask & *depth);
            if (count <= best) continue;
            best = count;
            depthFormat_ = format;
            if (best == std::bit_floor(mask)) break;
        }
        return {};
    };
    if (auto status = chooseDepth(depthStencilFormats, allowed & stencilCounts); !status) return status;
    if (!best) {
        constexpr VkFormat depthOnly[]{VK_FORMAT_D32_SFLOAT, VK_FORMAT_D16_UNORM};
        if (auto status = chooseDepth(depthOnly, allowed); !status) return status;
    }
    if (!best) return fail("No Vulkan depth attachment format");
    samples_ = static_cast<VkSampleCountFlagBits>(best);
    return {};
}

Status VulkanFrames::resize(VkExtent2D size, PresentMode mode, const FrameStyle* style) {
    if (!size.width || !size.height) {
        dirty_ = true;
        return {};
    }
    const bool resized = requested_.width != size.width || requested_.height != size.height;
    bool rebuild = dirty_ || resized;
    auto selected = display_.activeMode;
    if (rebuild || mode != requestedMode_) {
        auto choice = display_.choosePresentMode(mode);
        if (!choice) return std::unexpected(std::move(choice).error());
        requestedMode_ = mode;
        selected = *choice;
        rebuild = rebuild || selected != display_.activeMode;
    }
    const bool graph = style && style->graph;
    const bool effects = !graph && style && !style->effects.empty();
    const bool offscreen = graph || effects;
    const bool reroute = offscreen != (graph_ || post_);
    const bool rebind = graph ? !graph_ || !graph_->adopt(style->graph) : static_cast<bool>(graph_);
    if (!rebuild && !reroute && !rebind) return {};
    if (display_.swapchain) {
        if (rebuild) {
            auto status = check(vkDeviceWaitIdle(gpu_.device), "Wait before swapchain recreation");
            if (!status) return status;
        } else {
            for (auto& frame : activeFrames())
                if (auto status = frame->reuse(gpu_, timeline_); !status) return status;
        }
    }
    clearTargets();
    if (rebuild) {
        if (resized) continuousSuboptimal_ = false;
        requested_ = size;
        auto ready = display_.resize(size, selected);
        if (!ready) return std::unexpected(std::move(ready).error());
        dirty_ = !*ready;
        if (dirty_) {
            pipeline_.reset();
            return {};
        }
    }
    const auto oldFormat = colorFormat_;
    const auto oldDepth = depthFormat_;
    const auto oldSamples = samples_;
    if (auto status = selectAttachments(offscreen, graph && style->graph->hdr); !status) return status;
    for (std::size_t i = 0; i < outputs_.size(); ++i) {
        auto& pass = outputs_[i];
        if (pass && !pass->rebind(display_.extent, display_.format,
                                  i ? depthFormat_ : VK_FORMAT_UNDEFINED, display_.views.size()))
            pass.reset();
    }
    info_.activeMsaaSamples = static_cast<std::uint16_t>(samples_);
    // A single-sample window can render straight to the acquired view.
    // Wait for its actual draw runs before choosing a depth/stencil pass.
    if (!offscreen && samples_ == VK_SAMPLE_COUNT_1_BIT) {
        pipeline_.reset();
        return {};
    }
    if (!pipeline_ || reroute || oldFormat != colorFormat_ || oldDepth != depthFormat_ || oldSamples != samples_) {
        pipeline_ = std::make_unique<Pipeline>(gpu_.device, gpu_.pipelineCache.get());
        auto status = pipeline_->init(colorFormat_, textureLayout_, depthFormat_, samples_, offscreen || display_.embedded);
        if (!status) return status;
    }
    if (graph) {
        graph_ = std::make_unique<GraphTargets>(gpu_, display_, *pipeline_);
        return graph_->init(style->graph, textureLayout_, colorFormat_, depthFormat_, samples_);
    }
    if (effects) {
        post_ = std::make_unique<PostProcess>(gpu_, display_);
        if (auto status = post_->init(colorFormat_, textureLayout_); !status) return status;
    }
    targets_.reserve(display_.views.size());
    const bool resolve = samples_ != VK_SAMPLE_COUNT_1_BIT;
    for (std::size_t i = 0; i < display_.views.size(); ++i) {
        const auto view = post_ ? post_->sceneView(i) : display_.views[i];
        auto& target = targets_.emplace_back();
        auto depth = target.depth.create(gpu_, display_.extent, depthFormat_, samples_,
                                         VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT, VK_IMAGE_ASPECT_DEPTH_BIT);
        if (!depth) return depth;
        if (resolve) {
            auto color = target.color.create(gpu_, display_.extent, colorFormat_, samples_,
                                             VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT, VK_IMAGE_ASPECT_COLOR_BIT);
            if (!color) return color;
        }
        const VkImageView attachments[]{resolve ? target.color.view : view, target.depth.view, view};
        const VkFramebufferCreateInfo create{VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO, nullptr, 0,
            pipeline_->renderPass, resolve ? 3u : 2u, attachments, display_.extent.width, display_.extent.height, 1};
        auto status = createHandle(target.framebuffer, "Create framebuffer", vkCreateFramebuffer, gpu_.device, &create);
        if (!status) return status;
    }
    return {};
}

Status VulkanFrames::record(WindowId window, std::span<const Quad> quads, const std::shared_ptr<const TextureBatch>& textures,
                            bool upload, const FrameStyle* style, GpuProfile::Request profile) {
    if (static_cast<bool>(graph_) != (style && style->graph) ||
        static_cast<bool>(post_) != (!graph_ && style && !style->effects.empty()))
        return fail("Vulkan frame effects changed after image acquisition");
    auto& frame = currentFrame();
    frame.textures = textures;
    frame.scenes.clear();
    frame.jobs.clear();
    frame.colorRanges.clear();
    frame.depthRanges.clear();

    const auto ui = OverlayRange::select(quads, window, [](const Quad& quad) { return quad.overlayWindow; });
    if (auto status = frame.sprites.prepare(gpu_.physical, quads, textures->descriptors(), ui, overlayPacking_,
                                            textures->textureIndices()); !status)
        return status;
    const auto& draws = frame.sprites.draws();
    const auto runs = draws.runs();
    const auto windowTarget = [&](std::span<const vulkan::DrawRun> visible, Pipeline*& pipeline)
            -> Result<Fullscreen::Output> {
        const bool depth = textures->needsVariants() && vulkan::WindowPass::needsDepth(quads, visible);
        auto pass = outputPass(depth);
        if (!pass) return std::unexpected(std::move(pass).error());
        pipeline = &(*pass)->pipeline;
        // A mesh-only view can skip compilation of all built-in sprite variants.
        if (!pipeline->sprite(0) && !visible.empty() && (!textures->needsVariants() ||
                std::ranges::any_of(visible, [&](const auto& run) { return Pipeline::builtInSprite(quads[run.first]); }))) {
            if (auto status = pipeline->ensureSprites(); !status) return std::unexpected(std::move(status).error());
        }
        return (*pass)->output(*image_, display_.views[*image_]);
    };
    Pipeline* colorPipeline = pipeline_.get();
    bool clearDepth = true;
    if (auto status = frame.visibility.prepare(frame.sprites, quads, *textures, display_.extent); !status)
        return status;
    const DrawSource source{display_.extent, quads, *textures, frame.sprites.buffer(),
                            frame.sprites.meshOffset(), frame.sprites.indexOffset(),
                            frame.visibility.size() ? &frame.visibility : nullptr};
    const bool adaptive = jobs_.workerCount > 1 && jobs_.adaptive();
    const auto workload = adaptive ? std::bit_width(runs.size()) : 0;
    if (workload != workload_) {
        workload_ = workload;
        recording_ = detail::DispatchPolicy(std::max<std::size_t>(1, jobs_.workerCount));
    }
    constexpr std::size_t drawsPerJob = 64;
    const auto addRange = [&](std::size_t first, std::size_t end) {
        auto& scene = frame.scenes.back();
        auto& ranges = scene.depth ? frame.depthRanges : frame.colorRanges;
        ranges.push_back({first, end});
        const auto beginRun = draws.offset(first), endRun = draws.offset(end);
        if (!beginRun || !endRun || *endRun < *beginRun) return false;
        const auto size = *endRun - *beginRun;
        const auto count = std::min((size + drawsPerJob - 1) / drawsPerJob, recording_.participants());
        const auto index = frame.scenes.size() - 1;
        scene.count += count;
        for (std::size_t i = 0; i < count; ++i)
            frame.jobs.push_back({index, *beginRun + i * size / count, *beginRun + (i + 1) * size / count});
        return true;
    };
    const auto addScene = [&](GraphTargets::View view, bool depth, std::size_t first, std::size_t end) {
        frame.scenes.push_back({view, depth ? graph_->depthPipeline() : colorPipeline,
                                depth ? &frame.depthPrograms : &frame.programs, frame.jobs.size(), 0, depth});
        return addRange(first, end);
    };
    const bool plainWindow = !graph_ && !post_ && !profile;
    if (graph_) {
        if (auto status = graph_->begin(*image_, style->background); !status) return status;
        const auto& nodes = style->graph->nodes;
        const auto visible = quads.first(ui.sceneEnd);
        const auto offset = [&](std::uint64_t pass) -> std::size_t {
            return std::ranges::lower_bound(visible, pass, {}, &Quad::pass) - visible.begin();
        };
        for (std::size_t i = 0; i < nodes.size(); ++i) {
            const auto& node = nodes[i];
            if (node.kind == GraphKind::Fullscreen || node.kind == GraphKind::Compute) continue;
            const std::uint64_t first = node.firstPass;
            if (!addScene(graph_->scene(i), node.kind == GraphKind::Depth, offset(first), offset(first + node.passCount)))
                return fail("Invalid Vulkan graph draw range");
        }
    } else {
        VkFramebuffer framebuffer{};
        if (colorPipeline) framebuffer = targets_[*image_].framebuffer;
        else {
            auto target = windowTarget(runs, colorPipeline);
            if (!target) return std::unexpected(std::move(target).error());
            framebuffer = target->framebuffer;
            clearDepth = target->depth;
        }
        // Preserve independent scene/overlay recording for custom pipelines,
        // GPU timestamps and passes that perform resource transfers.
        const bool contiguous = plainWindow && ui.first == ui.sceneEnd && vulkan::WindowCommands::simplePass(*textures);
        if (!addScene({display_.extent, framebuffer, {}}, false, 0, contiguous ? ui.end : ui.sceneEnd) ||
            (!post_ && !contiguous && ui.first != ui.end && !addRange(ui.first, ui.end)))
            return fail("Invalid Vulkan window draw range");
    }
    const auto prepare = [&](Pipeline& pipeline, Pipeline::Batch& batch, const auto& ranges) -> Status {
        if (!textures->needsVariants() || ranges.empty()) return pipeline.prepare({}, *textures, batch);
        return pipeline.prepare(quads, *textures, batch, ranges, runs);
    };
    if (auto status = prepare(*colorPipeline, frame.programs, frame.colorRanges); !status) return status;
    if (!frame.depthRanges.empty()) {
        auto status = prepare(*graph_->depthPipeline(), frame.depthPrograms, frame.depthRanges);
        if (!status) return status;
    }
    Fullscreen::Output output{};
    Pipeline* overlayPipeline{};
    if (graph_ || post_) {
        auto target = windowTarget(draws.overlays(), overlayPipeline);
        if (!target) return std::unexpected(std::move(target).error());
        output = *target;
        const std::array ranges{Pipeline::DrawRange{ui.first, ui.end}};
        if (auto status = prepare(*overlayPipeline, frame.overlayPrograms, ranges); !status) return status;
    }
    const auto count = frame.jobs.size();
    const bool direct = count == 1;
    const auto timed = [&](auto&& record) {
        using Clock = std::chrono::steady_clock;
        if (!adaptive || runs.size() <= drawsPerJob) return record();
        const auto start = Clock::now();
        record();
        recording_.observe(std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now() - start).count());
    };
    frame.timer.prepare(gpu_, profile, frame.jobs, runs, quads);
    if (count > 1) {
        Status status;
        timed([&] { status = frame.recordSecondary(gpu_, jobs_, source); });
        if (!status) return status;
    }
    const auto workers = count < 2 ? count : std::ranges::count(frame.recordingWorkers, 1);
    info_.peakRecordingWorkers = std::max(info_.peakRecordingWorkers, static_cast<std::uint32_t>(workers));
    info_.peakCommandBuffers = std::max(info_.peakCommandBuffers, static_cast<std::uint32_t>(count));

    const auto background = style ? style->background : FrameStyle{}.background;
    // Only standard sprites without depth, stencil or custom states are
    // cacheable. A frame requiring a different pass invalidates its slot.
    const auto plan = frame.cached.select(direct && plainWindow, quads, frame.sprites, *textures,
                                          background, display_.views.size(), *image_);
    if (plan.recorded) {
        frame.command = plan.recorded;
        return {};
    }
    if (plan.reset) {
        if (auto status = frame.primary.reset(); !status) return status;
    }

    auto command = frame.primary.take(VK_COMMAND_BUFFER_LEVEL_PRIMARY);
    if (!command) return std::unexpected(std::move(command).error());
    frame.command = *command;
    const VkCommandBufferUsageFlags flags = plan.reusable ? 0 : VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    const VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO, nullptr, flags, nullptr};
    if (auto status = check(vkBeginCommandBuffer(frame.command, &begin), "Begin primary command buffer"); !status)
        return status;
    if (profile) frame.timer.begin(frame.command);
    if (upload) {
        textures->upload(frame.command);
        if (textures->shadows().dirty) {
            if (profile) frame.timer.pass(frame.command, GpuPass::Shadow);
            textures->shadows().record(frame.command);
        }
    }
    frame.visibility.record(frame.command);
    const auto color = clearColor(colorFormat_, background);
    const auto execute = [&](const Frame::Scene& scene) {
        if (profile) frame.timer.scene(frame.command, scene.first, scene.count);
        VkClearValue values[]{color, {}};
        values[1].depthStencil = {1.f, 0};
        if (scene.depth) values[0].color = {{1, 1, 1, 1}};
        const VkRenderPassBeginInfo pass{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO, nullptr, scene.pipeline->renderPass,
            scene.view.framebuffer, {{0, 0}, scene.view.extent}, clearDepth ? 2u : 1u, values};
        vkCmdBeginRenderPass(frame.command, &pass, direct ? VK_SUBPASS_CONTENTS_INLINE :
                                                           VK_SUBPASS_CONTENTS_SECONDARY_COMMAND_BUFFERS);
        if (direct && scene.count) {
            const auto& job = frame.jobs.front();
            timed([&] {
                recordDraws(frame.command, *scene.pipeline, scene.view, *scene.variants, source,
                            runs.subspan(job.first, job.end - job.first), frame.timer.job(0));
            });
        } else if (scene.count) {
            vkCmdExecuteCommands(frame.command, static_cast<std::uint32_t>(scene.count), frame.secondary.data() + scene.first);
        }
        vkCmdEndRenderPass(frame.command);
    };
    const auto overlay = [&](VkCommandBuffer cmd, VkExtent2D extent) {
        if (!draws.overlays().empty()) {
            if (profile) frame.timer.pass(cmd, GpuPass::UI);
            recordDraws(cmd, *overlayPipeline, {extent, {}, {}}, frame.overlayPrograms, source, draws.overlays());
        }
    };
    const Fullscreen::Final final{output, overlay};
    if (graph_) {
        const auto& nodes = style->graph->nodes;
        std::size_t scene{};
        for (std::size_t i = 0; i < nodes.size(); ++i) {
            if (nodes[i].kind == GraphKind::Fullscreen) {
                if (profile) frame.timer.pass(frame.command, GpuPass::PostProcess);
                if (auto status = graph_->fullscreen(frame.command, i, frame.effects, final); !status) return status;
            } else if (nodes[i].kind == GraphKind::Compute) {
                if (profile) frame.timer.pass(frame.command, GpuPass::PostProcess);
                graph_->dispatch(frame.command, i);
            } else {
                execute(frame.scenes[scene++]);
            }
        }
        graph_->finish();
    } else {
        execute(frame.scenes.front());
    }
    if (post_) {
        if (profile) frame.timer.pass(frame.command, GpuPass::PostProcess);
        auto status = post_->record(frame.command, *pipeline_, *image_, *style, frame.effects, final);
        if (!status) return status;
    }
    if (profile) frame.timer.end(frame.command, profile);
    if (display_.embedded) display_.embedded->record(frame.command);
    if (auto status = check(vkEndCommandBuffer(frame.command), "End primary command buffer"); !status) return status;
    if (plan.reusable) frame.cached.store(*image_, frame.command);
    return {};
}

Status VulkanFrames::submit(Frame& frame, VkSemaphore signal) {
    const auto next = submitted_ + 1;
    const auto waitCount = signal ? 1u : 0u;
    const auto signalCount = waitCount + (timeline_ ? 1u : 0u);
    const auto firstSignal = 1u - waitCount;
    if (gpu_.submit2) {
        const VkSemaphoreSubmitInfoKHR wait{VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO_KHR, nullptr,
            frame.acquired, 0, VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT_KHR, 0};
        const VkSemaphoreSubmitInfoKHR signals[]{
            {VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO_KHR, nullptr, signal, 0, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT_KHR, 0},
            {VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO_KHR, nullptr, timeline_, next, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT_KHR, 0}};
        const VkCommandBufferSubmitInfoKHR command{VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO_KHR,
            nullptr, frame.command, 0};
        const VkSubmitInfo2KHR submit{VK_STRUCTURE_TYPE_SUBMIT_INFO_2_KHR, nullptr, 0,
            waitCount, &wait, 1, &command, signalCount, signals + firstSignal};
        const auto result = gpu_.submit2(gpu_.queue, 1, &submit, frame.fence);
        if (auto status = check(result, "vkQueueSubmit2KHR"); !status) return status;
    } else {
        const VkSemaphore signals[]{signal, timeline_};
        const std::uint64_t values[]{0, next};
        const VkTimelineSemaphoreSubmitInfoKHR timelineInfo{VK_STRUCTURE_TYPE_TIMELINE_SEMAPHORE_SUBMIT_INFO_KHR,
            nullptr, waitCount, values, signalCount, values + firstSignal};
        const VkPipelineStageFlags stage = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
        const VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO, timeline_ ? &timelineInfo : nullptr,
            waitCount, &frame.acquired, &stage, 1, &frame.command, signalCount, signals + firstSignal};
        const auto result = vkQueueSubmit(gpu_.queue, 1, &submit, frame.fence);
        if (auto status = check(result, "vkQueueSubmit"); !status) return status;
    }
    frame.completion = ++submitted_;
    return {};
}

Status VulkanFrames::acquire(VkExtent2D size, PresentMode mode, const FrameStyle* style) {
    if (auto status = resize(size, mode, style); !status) return status;
    if (dirty_) return {};
    if (display_.embedded) {
        image_ = 0;
        return {};
    }

    auto& frame = currentFrame();
    if (auto status = frame.reuse(gpu_, timeline_); !status) return status;
    std::uint32_t index{};
    const auto acquired = vkAcquireNextImageKHR(gpu_.device, display_.swapchain,
        50'000'000, frame.acquired, VK_NULL_HANDLE, &index);
    if (acquired == VK_TIMEOUT || acquired == VK_NOT_READY) return {};
    if (acquired == VK_ERROR_OUT_OF_DATE_KHR) {
        dirty_ = true;
        return {};
    }
    if (acquired != VK_SUCCESS && acquired != VK_SUBOPTIMAL_KHR)
        return check(acquired, "Acquire swapchain image");
    image_ = index;
    dirty_ = acquired == VK_SUBOPTIMAL_KHR;
    return {};
}

Status VulkanFrames::present() {
    if (!image_) return {};
    const auto index = *image_;
    image_.reset();
    auto& frame = currentFrame();
    if (display_.embedded) {
        if (auto status = submit(frame, VK_NULL_HANDLE); !status) return status;
        if (auto status = frame.reuse(gpu_, timeline_); !status) return status;
        display_.embedded->publish();
        ++info_.presentedFrames;
        return {};
    }
    if (auto status = submit(frame, display_.finished[index]); !status) return status;
    const VkPresentInfoKHR present{VK_STRUCTURE_TYPE_PRESENT_INFO_KHR, nullptr, 1, &display_.finished[index],
        1, &display_.swapchain, &index, nullptr};
    const auto result = vkQueuePresentKHR(gpu_.presentQueue, &present);
    // Some drivers keep reporting SUBOPTIMAL even for a newly created swapchain.
    // Retry once per uninterrupted run, combining acquire and present for this frame.
    const bool suboptimal = dirty_ || result == VK_SUBOPTIMAL_KHR;
    dirty_ = result == VK_ERROR_OUT_OF_DATE_KHR || (suboptimal && !continuousSuboptimal_);
    continuousSuboptimal_ = suboptimal;
    if (result == VK_ERROR_OUT_OF_DATE_KHR) return {};
    if (result != VK_SUCCESS && result != VK_SUBOPTIMAL_KHR) return check(result, "Present frame");
    ++info_.presentedFrames;
    return {};
}

}
