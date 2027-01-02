#pragma once

// Uses the offscreen Vulkan helpers in vulkan_stages.cpp. Each instance
// occupies a distinct 2x2 pixel cell, so even a single bad index is visible.
namespace indexed {

enum class Geometry { Sprites, Meshes, Mixed };

struct Commands {
    const VulkanDevice& gpu;
    VkCommandPool pool{};
    VkCommandBuffer cmd{};

    explicit Commands(const VulkanDevice& device) : gpu(device) {
        const VkCommandPoolCreateInfo create{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO, nullptr, 0, gpu.family};
        CHECK(vkCreateCommandPool(gpu.device, &create, nullptr, &pool) == VK_SUCCESS);
        const VkCommandBufferAllocateInfo allocate{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO, nullptr,
                                                   pool, VK_COMMAND_BUFFER_LEVEL_PRIMARY, 1};
        CHECK(vkAllocateCommandBuffers(gpu.device, &allocate, &cmd) == VK_SUCCESS);
    }
    Commands(const Commands&) = delete;
    Commands& operator=(const Commands&) = delete;
    ~Commands() { vkDestroyCommandPool(gpu.device, pool, nullptr); }

    void submit() const {
        const VkSubmitInfo info{VK_STRUCTURE_TYPE_SUBMIT_INFO, nullptr, 0, nullptr, nullptr, 1, &cmd, 0, nullptr};
        CHECK(vkQueueSubmit(gpu.queue, 1, &info, VK_NULL_HANDLE) == VK_SUCCESS);
        CHECK(vkQueueWaitIdle(gpu.queue) == VK_SUCCESS);
    }
};

struct Image {
    std::array<std::uint8_t, 8> pixels{};
    Texture texture{2, 1, pixels};
    Asset<Texture> asset;

    void update(unsigned version) {
        pixels = {std::uint8_t(13 * version), std::uint8_t(version >> 2), std::uint8_t(version >> 8),
                  255, 255, 64, 128, 255};
        asset = MUST(Asset<Texture>::take({"Texture", sizeof(Texture), alignof(Texture), &texture, version}));
    }
};

struct Scene {
    static constexpr ModelVertex vertices[]{{-1,-1,0}, {1,-1,0}, {1,1,0}, {-1,1,0}};
    static constexpr std::uint32_t indices[]{0,1,2,2,3,0};
    Model plane{vertices, indices};
    Asset<Model> model = MUST(Asset<Model>::take({"Model", sizeof(Model), alignof(Model), &plane, 65536}));
    std::vector<Image> images;
    std::vector<MeshDraw> meshes;
    std::vector<Quad> quads;
    OverlayRange visible;

    Scene(Geometry kind, unsigned count, unsigned unique, bool grouped = false)
        : images(unique), meshes(count), quads(count), visible{count, count, count} {
        CHECK(count <= size.width * size.height / 4 && unique);
        for (unsigned i = 0; i < unique; ++i) images[i].update(i+1);
        for (unsigned i = 0; i < count; ++i) {
            auto& q = quads[i];
            const float x = float(2 * (i % (size.width/2))), y = float(2 * (i / (size.width/2)));
            q.color = {1,1,1,1};
            q.uv = {.375f,.5f,0,0}; // Nearest and linear differ on the same image.
            q.blend = MaterialBlend::Opaque;
            q.texture = &images[grouped ? i * unique / count : i % unique].asset;
            if (kind != Geometry::Meshes && (kind == Geometry::Sprites || (i / 8) % 2 == 0)) {
                q.xy = {x,y, x+2,y, x+2,y+2, x,y+2};
                continue;
            }
            auto& mesh = meshes[i];
            q.mesh = &mesh;
            mesh.model = &model;
            mesh.rowW = {0,0,0,1};
            mesh.screen = kind == Geometry::Mixed && i % 16 == 11; // Classic draw inside indexed runs.
            const float unit = mesh.screen ? 1.f : 2.f / size.width;
            const float bias = mesh.screen ? 0.f : -1.f;
            mesh.rowX = {unit,0,0,(x+1)*unit + bias};
            mesh.rowY = {0,unit,0,(y+1)*unit + bias};
        }
    }
    Scene(const Scene&) = delete;
    Scene& operator=(const Scene&) = delete;
};

class Renderer {
    const VulkanDevice& gpu_;
    Textures textures_;
    Attachment color_;
    vulkan::WindowPass pass_;
    vulkan::SpriteStream stream_;
    vulkan::Visibility visibility_;
    SpritePacking packing_;
    Pipeline::Batch programs_;
    VkFramebuffer target_{};

public:
    explicit Renderer(const VulkanDevice& gpu) : gpu_(gpu), textures_(gpu),
            pass_(gpu, size, color, depthFormat(gpu), 1),
            stream_(gpu.device, gpu.gpuVisibility != GpuVisibility::Off), visibility_(gpu) {
        MUST(textures_.init());
        MUST(color_.create(gpu, size, color, samples, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT |
            VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT, VK_IMAGE_ASPECT_COLOR_BIT));
        MUST(pass_.init(textures_.layout(), true));
        MUST(pass_.pipeline.ensureSprites());
        target_ = MUST(pass_.output(0, color_.view)).framebuffer;
    }
    ~Renderer() {
        pass_.clearTargets();
        color_.destroy(gpu_.device);
    }

    bool supported() const { return textures_.bindlessTextures(); }
    ShaderLimits limits() const { return textures_.limits(); }
    const vulkan::Visibility& visibility() const { return visibility_; }

    void bind(const Scene& scene, const std::shared_ptr<const TextureBatch>& batch) {
        MUST(stream_.prepare(gpu_.physical, scene.quads, batch->descriptors(), scene.visible, packing_,
                             batch->textureIndices()));
        MUST(visibility_.prepare(stream_, scene.quads, *batch, size));
        // Exercise both the fast sprite path and full variant selection.
        const std::span<const Quad> draws = scene.quads;
        MUST(pass_.pipeline.prepare(batch->needsVariants() ? draws : draws.first(0), *batch, programs_,
                                     {}, stream_.draws().runs()));
    }

    auto prepare(const Scene& scene, bool enabled) {
        auto batch = MUST(textures_.prepare(scene.quads, enabled));
        bind(scene, batch);
        return batch;
    }

    void record(VkCommandBuffer cmd, const Scene& scene, const TextureBatch& batch) {
        batch.upload(cmd);
        visibility_.record(cmd);
        VkClearValue clear[2]{};
        clear[1].depthStencil = {1, 0};
        const VkRenderPassBeginInfo begin{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO, nullptr,
            pass_.pipeline.renderPass, target_, {{0,0},size}, 2, clear};
        vkCmdBeginRenderPass(cmd, &begin, VK_SUBPASS_CONTENTS_INLINE);
        recordDraws(cmd, pass_.pipeline, {size, target_, {}}, programs_,
            {size, scene.quads, batch, stream_.buffer(), stream_.meshOffset(), stream_.indexOffset(), &visibility_},
            stream_.draws().runs());
        vkCmdEndRenderPass(cmd);
    }

    // Built-ins without graph inputs issue one draw per run, binding set 0
    // on each descriptor transition. Count outside of the timed region.
    auto counts(const TextureBatch& batch) const {
        const auto runs = stream_.draws().runs();
        unsigned binds{};
        VkDescriptorSet previous{};
        for (auto run : runs) {
            const auto set = batch.descriptors()[run.first];
            if (set != previous) ++binds;
            previous = set;
        }
        return std::pair{runs.size(), binds};
    }

    auto pixels(const Scene& scene, const TextureBatch& batch) {
        return capture(gpu_, color_.image, [&](VkCommandBuffer cmd, auto) { record(cmd, scene, batch); });
    }

    void passRanges() {
        Scene scene(Geometry::Meshes, 64, 1);
        for (unsigned i = 0; i < scene.quads.size(); ++i) {
            scene.quads[i].pass = i / 16;
            if (i >= 48) scene.quads[i].blend = MaterialBlend::Alpha;
        }
        const auto batch = prepare(scene, false);
        CHECK(pixels(scene, *batch)[3] == 255);
        const auto runs = stream_.draws().runs();
        CHECK(runs.size() == 4);
        Pipeline::Batch subset;
        constexpr Pipeline::DrawRange ranges[]{{48, 64}, {16, 32}};
        MUST(pass_.pipeline.prepare(scene.quads, *batch, subset, ranges, runs));
        CHECK(subset.first == 16 && subset[16] && subset[48] && subset[16] != subset[48]);
        constexpr Pipeline::DrawRange split[]{{16, 29}};
        CHECK(!pass_.pipeline.prepare(scene.quads, *batch, subset, split, runs));
    }

    void alternatingLayouts() {
        if (!supported()) return;
        Scene scene(Geometry::Meshes, 256, 4);
        const auto scattered = prepare(scene, true);
        CHECK(scattered->indexedLayout() && programs_.retained.size() == 1);
        const auto indexed = programs_[0];
        std::weak_ptr state = programs_.retained.front();
        CHECK(pixels(scene, *scattered)[3] == 255);
        Scene sorted(Geometry::Meshes, 256, 4, true);
        const auto grouped = prepare(sorted, true);
        const auto classic = programs_[0];
        CHECK(!grouped->indexedLayout() && classic != indexed && !state.expired());
        bind(scene, scattered);
        CHECK(programs_[0] == indexed);
        bind(sorted, grouped);
        CHECK(programs_[0] == classic && !state.expired());
        // Both variants leave the cache when their state disappears.
        Scene sprites(Geometry::Sprites, 64, 1);
        prepare(sprites, true);
        CHECK(state.expired());
    }

    void cachedOverlay() {
        if (!supported()) return;
        Scene scene(Geometry::Sprites, 64, 2);
        scene.images[0].update(81001);
        for (auto& q : scene.quads) q.overlayWindow = 1;
        scene.visible = {0, 0, scene.quads.size()};
        vulkan::WindowCommands cache;
        const auto select = [&](const TextureBatch& batch, bool single = true) {
            return cache.select(single, scene.quads, stream_, batch, {}, 1, 0);
        };
        {
            const auto upload = prepare(scene, true);
            CHECK(upload->indexedLayout() && !select(*upload).reusable);
            CHECK(pixels(scene, *upload)[3] == 255);
        }
        const auto plan = [&](bool single = true, bool indexed = true) {
            return select(*prepare(scene, indexed), single);
        };
        Commands commands(gpu_);
        {
            const auto batch = prepare(scene, true);
            const auto first = select(*batch);
            CHECK(first.reset && first.reusable);
            const VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO, nullptr, 0, nullptr};
            CHECK(vkBeginCommandBuffer(commands.cmd, &begin) == VK_SUCCESS);
            record(commands.cmd, scene, *batch);
            CHECK(vkEndCommandBuffer(commands.cmd) == VK_SUCCESS);
            cache.store(0, commands.cmd);
        }
        const auto replay = [&] {
            CHECK(plan().recorded == commands.cmd);
            commands.submit();
            return capture(gpu_, color_.image, [](VkCommandBuffer, auto) {});
        };
        const auto original = replay();
        // Reordering later instances changes the vertex buffer only.
        std::swap(scene.quads[2].texture, scene.quads[3].texture);
        const auto reordered = replay();
        CHECK(reordered != original && reordered == pixels(scene, *prepare(scene, true)));
        // Reordering the first occurrence changes the table mapping.
        std::swap(scene.quads[0].texture, scene.quads[1].texture);
        const auto changed = plan();
        CHECK(changed.reset && !changed.recorded);
        CHECK(!plan(false).reusable && plan().reset);
        CHECK(plan(true, false).reset && plan().reset);
    }
};

void compare(Renderer& renderer, Geometry kind, unsigned count, unsigned unique, bool grouped = false) {
    Scene scene(kind, count, unique, grouped);
    const auto shader = kind == Geometry::Mixed ? program("push_constants", renderer.limits()) : ProgramPtr{};
    std::vector<std::uint32_t> words(shader ? shader->wordCount : 0, std::bit_cast<std::uint32_t>(.5f));
    ShaderDraw material{shader.get(), words, {}};
    if (kind == Geometry::Mixed) {
        scene.quads[3].renderTexture = 0;
        scene.quads[4].state.colorMask = 7;
        scene.quads[5].shader = scene.quads[9].shader = &material;
        for (unsigned i = 0; i < count; ++i)
            scene.quads[i].filter = (i / unique) % 2 ? MaterialFilter::Linear : MaterialFilter::Nearest;
    }
    auto reference = renderer.prepare(scene, false);
    CHECK(!reference->indexedLayout());
    const auto rgba = renderer.pixels(scene, *reference);
    CHECK(rgba[3] == 255);
    auto batch = renderer.prepare(scene, true);
    const bool indexed = renderer.supported() && unique > 1 && !grouped;
    CHECK(bool(batch->indexedLayout()) == indexed);
    if (grouped) {
        const auto [draws, binds] = renderer.counts(*batch);
        CHECK(draws == unique && binds == unique && batch->textureIndices().empty());
    }
    if (indexed) {
        CHECK(batch->indexed(0) && batch->indexed(1));
        CHECK(batch->textureIndices()[0] != batch->textureIndices()[1]);
        if (kind == Geometry::Mixed) {
            CHECK(!batch->indexed(3) && batch->indexed(4) && !batch->indexed(11));
            CHECK(!batch->indexed(5) && !batch->indexed(9) && batch->material(5).set);
            CHECK(batch->textureIndices()[0] != batch->textureIndices()[unique]);
        } else if (unique > vulkan::indexedCapacity) {
            CHECK(batch->indexed(vulkan::indexedCapacity - 1));
            CHECK(!batch->indexed(vulkan::indexedCapacity));
        } else {
            const auto [draws, binds] = renderer.counts(*batch);
            CHECK(draws == 1 && binds == 1);
        }
    }
    CHECK(renderer.pixels(scene, *batch) == rgba);
    if (kind != Geometry::Mixed) return;
    // A retained batch must survive a texture replacement. Replay its
    // commands with the same instance ordering after the new upload.
    scene.images.front().update(70001);
    const auto replaced = renderer.prepare(scene, true);
    const auto updated = renderer.pixels(scene, *replaced);
    CHECK(updated != rgba);
    renderer.bind(scene, batch);
    CHECK(renderer.pixels(scene, *batch) == rgba);
    CHECK(renderer.pixels(scene, *renderer.prepare(scene, false)) == updated);
}

void overlay(Renderer& renderer) {
    // The first window's sprites must not shift the indices in the second.
    // One texture with two different filters needs two distinct slots.
    Scene scene(Geometry::Sprites, 64, 1);
    for (unsigned i = 0; i < scene.quads.size(); ++i) {
        scene.quads[i].overlayWindow = i < 3 ? 1 : 2;
        scene.quads[i].filter = i % 2 ? MaterialFilter::Nearest : MaterialFilter::Linear;
    }
    scene.visible = OverlayRange::select(std::span<const Quad>(scene.quads), 2,
                                         [](const Quad& q) { return q.overlayWindow; });
    const auto rgba = renderer.pixels(scene, *renderer.prepare(scene, false));
    CHECK(!rgba[3] && rgba[6 * 4 + 3] == 255 && rgba[6 * 4] != rgba[8 * 4]);
    const auto batch = renderer.prepare(scene, true);
    if (renderer.supported()) CHECK(batch->indexed(3) && batch->textureIndices()[3] != batch->textureIndices()[4]);
    CHECK(renderer.pixels(scene, *batch) == rgba);
    // Identical geometry but a different texture order must refresh the indices.
    scene.quads[3].filter = scene.quads[4].filter;
    const auto changed = renderer.pixels(scene, *renderer.prepare(scene, true));
    CHECK(changed != rgba && changed == renderer.pixels(scene, *renderer.prepare(scene, false)));
}

void measureFrames(const VulkanDevice& gpu, const VkPhysicalDeviceProperties& properties, Renderer& renderer,
                   const Scene& scene, bool enabled, auto order, auto describe) {
    constexpr unsigned warmup = 8, frames = 60;
    const auto device = gpu.device;
    Commands commands(gpu);
    const auto cmd = commands.cmd;
    VkQueryPool timestamps{};
    if (gpu.timestampBits) {
        const VkQueryPoolCreateInfo query{VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO, nullptr, 0,
                                           VK_QUERY_TYPE_TIMESTAMP, 2, 0};
        CHECK(vkCreateQueryPool(device, &query, nullptr, &timestamps) == VK_SUCCESS);
    }
    std::array<double,frames> cpu{}, gpuTime{}, total{};
    using Clock = std::chrono::steady_clock;
    using Micros = std::chrono::duration<double, std::micro>;
    for (unsigned frame = 0; frame < warmup + frames; ++frame) {
        const auto start = Clock::now();
        order();
        const auto batch = renderer.prepare(scene, enabled);
        CHECK(vkResetCommandPool(device, commands.pool, 0) == VK_SUCCESS);
        const VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO, nullptr,
                                              VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT, nullptr};
        CHECK(vkBeginCommandBuffer(cmd, &begin) == VK_SUCCESS);
        if (timestamps) {
            vkCmdResetQueryPool(cmd, timestamps, 0, 2);
            vkCmdWriteTimestamp(cmd, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, timestamps, 0);
        }
        renderer.record(cmd, scene, *batch);
        if (timestamps) vkCmdWriteTimestamp(cmd, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, timestamps, 1);
        CHECK(vkEndCommandBuffer(cmd) == VK_SUCCESS);
        const auto recorded = Clock::now();
        commands.submit();
        const auto finished = Clock::now();
        if (frame < warmup) continue;
        const auto i = frame - warmup;
        if (!i) describe(*batch, frames);
        cpu[i] = Micros(recorded - start).count();
        total[i] = Micros(finished - start).count();
        if (timestamps) {
            std::uint64_t ticks[2]{};
            CHECK(vkGetQueryPoolResults(device, timestamps, 0, 2, sizeof(ticks), ticks,
                                        sizeof(ticks[0]), VK_QUERY_RESULT_64_BIT) == VK_SUCCESS);
            gpuTime[i] = vulkan::GpuTimer::ticks(ticks[0], ticks[1], gpu.timestampBits) *
                         double(properties.limits.timestampPeriod) / 1000.;
        }
    }
    auto report = [](const char* label, auto& values) {
        std::ranges::sort(values);
        std::printf(" %s_p50_us=%.2f %s_p95_us=%.2f", label,
            (values[frames/2-1] + values[frames/2]) * .5, label, values[frames*95/100-1]);
    };
    report("cpu", cpu);
    if (timestamps) report("gpu", gpuTime);
    report("total", total);
    std::puts("");
    if (timestamps) vkDestroyQueryPool(device, timestamps, nullptr);
}

void benchmark(const VulkanDevice& gpu, const VkPhysicalDeviceProperties& properties,
               Renderer& renderer, Geometry kind, bool enabled, unsigned unique, bool grouped) {
    constexpr unsigned objects = 4096;
    Scene scene(kind, objects, unique, grouped);
    measureFrames(gpu, properties, renderer, scene, enabled, [] {}, [&](const TextureBatch& batch, unsigned frames) {
        const bool indexed = bool(batch.indexedLayout());
        CHECK(indexed == (enabled && !grouped));
        const auto [draws, binds] = renderer.counts(batch);
        CHECK(draws == (indexed ? 1 : grouped ? unique : objects) && binds == draws);
        std::printf("%s indexed=%d instances=%u textures=%u draws=%zu binds=%u frames=%u grouped=%d enabled=%d",
            kind == Geometry::Sprites ? "sprites" : "meshes", indexed, objects, unique, draws, binds,
            frames, grouped, enabled);
    });
}

#include "VulkanVisibility.hpp"
#include "benchmarks/VulkanCompute.hpp"

void exercise(bool measure, bool grouped, bool visibilityBench, bool computeBench) {
    std::uint32_t available = VK_API_VERSION_1_0;
    const auto version = reinterpret_cast<PFN_vkEnumerateInstanceVersion>(
        vkGetInstanceProcAddr(VK_NULL_HANDLE, "vkEnumerateInstanceVersion"));
    if (version) CHECK(version(&available) == VK_SUCCESS);
    VkApplicationInfo app{};
    app.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO;
    app.apiVersion = available >= VK_API_VERSION_1_2 ? VK_API_VERSION_1_2 : VK_API_VERSION_1_0;
    VkInstanceCreateInfo create{};
    create.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
    create.pApplicationInfo = &app;
    VkInstance instance{};
    CHECK(vkCreateInstance(&create, nullptr, &instance) == VK_SUCCESS);
    {
        VulkanDevice gpu;
        GraphicsOptions options{};
        options.bindlessTextures = app.apiVersion >= VK_API_VERSION_1_2;
        options.gpuVisibility = visibilityBench || !measure ? GpuVisibility::On : GpuVisibility::Off;
        MUST(gpu.init(instance, VK_NULL_HANDLE, options));
        VkPhysicalDeviceProperties properties{};
        vkGetPhysicalDeviceProperties(gpu.physical, &properties);
        Renderer renderer(gpu);
        std::printf("device=%s indexed_supported=%d capacity=%u\n",
                    properties.deviceName, renderer.supported(), vulkan::indexedCapacity);
        if (computeBench) {
            benchmarkCompute(gpu, properties);
        } else if (visibilityBench) {
            benchmarkVisibility(gpu, properties, renderer);
        } else if (measure) {
            for (auto kind : {Geometry::Sprites, Geometry::Meshes}) {
                const auto run = [&](unsigned unique) {
                    benchmark(gpu, properties, renderer, kind, false, unique, grouped);
                    if (renderer.supported()) benchmark(gpu, properties, renderer, kind, true, unique, grouped);
                };
                if (grouped) for (auto unique : {1u, 4u, 64u}) run(unique);
                else run(256);
            }
        } else {
            if (gpu.compute) checkForwardPlus(gpu);
            if (gpu.compute) checkGpuParticles(gpu);
            checkVisibility(gpu, renderer);
            renderer.passRanges();
            renderer.alternatingLayouts();
            renderer.cachedOverlay();
            compare(renderer, Geometry::Sprites, 64, 1);
            compare(renderer, Geometry::Sprites, 4096, 64, true);
            compare(renderer, Geometry::Meshes, 4096, 4, true);
            compare(renderer, Geometry::Sprites, 256, 16);
            compare(renderer, Geometry::Meshes, 256, 16);
            compare(renderer, Geometry::Mixed, 256, 16);
            overlay(renderer);
            if (renderer.supported())
                compare(renderer, Geometry::Sprites, vulkan::indexedCapacity + 4, vulkan::indexedCapacity + 4);
        }
    }
    vkDestroyInstance(instance, nullptr);
}

} // namespace indexed
