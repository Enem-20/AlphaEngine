#include "Check.hpp"
#include "ForwardPlusTests.hpp"
#include "SpriteBatch.hpp"
#include "vulkan/Attachment.hpp"
#include "vulkan/GpuTimer.hpp"
#include "vulkan/GpuParticles.hpp"
#include "vulkan/TemporalResolve.hpp"
#include <Alpha/Engine/Particles.hpp>
#include "vulkan/IndexedCapacity.hpp"
#include "vulkan/PostProcess.hpp"
#include "vulkan/Record.hpp"
#include "vulkan/Visibility.hpp"
#include "vulkan/WindowCommands.hpp"
#include "vulkan/WindowPass.hpp"

#include <chrono>
#include <bit>
#include <fstream>
#include <random>
#include <string_view>

using namespace Alpha::Engine;
using namespace Alpha::Engine::Render;

namespace {

constexpr VkExtent2D size{128, 128};
static_assert(vulkan::GpuTimer::ticks(0xfffffffe, 3, 32) == 5);
static_assert(vulkan::GpuTimer::ticks(UINT64_MAX, 0, 64) == 1);
constexpr auto color = VK_FORMAT_R8G8B8A8_UNORM;
constexpr auto samples = VK_SAMPLE_COUNT_1_BIT;
constexpr VkDeviceSize bytes = size.width * size.height * 4;

void open(VkInstance instance, VulkanDevice& gpu) {
    std::uint32_t count{};
    CHECK(vkEnumeratePhysicalDevices(instance, &count, nullptr) == VK_SUCCESS && count);
    std::vector<VkPhysicalDevice> devices(count);
    CHECK(vkEnumeratePhysicalDevices(instance, &count, devices.data()) == VK_SUCCESS);
    for (auto physical : devices) {
        vkGetPhysicalDeviceQueueFamilyProperties(physical, &count, nullptr);
        std::vector<VkQueueFamilyProperties> families(count);
        vkGetPhysicalDeviceQueueFamilyProperties(physical, &count, families.data());
        for (std::uint32_t i = 0; i < count; ++i) {
            if (!(families[i].queueFlags & VK_QUEUE_GRAPHICS_BIT)) continue;
            gpu.physical = physical;
            gpu.family = i;
            break;
        }
        if (gpu.physical) break;
    }
    CHECK(gpu.physical);
    VkPhysicalDeviceFeatures supported{}, enabled{};
    vkGetPhysicalDeviceFeatures(gpu.physical, &supported);
    enabled.geometryShader = gpu.geometry = supported.geometryShader;
    enabled.tessellationShader = gpu.tessellation = supported.tessellationShader;
    enabled.fillModeNonSolid = gpu.wireframe = supported.fillModeNonSolid;
    enabled.textureCompressionBC = gpu.textureBC = supported.textureCompressionBC;
    enabled.textureCompressionETC2 = gpu.textureETC2 = supported.textureCompressionETC2;
    const float priority = 1;
    const VkDeviceQueueCreateInfo queue{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO, nullptr, 0,
                                        gpu.family, 1, &priority};
    VkDeviceCreateInfo info{};
    info.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO;
    info.queueCreateInfoCount = 1;
    info.pQueueCreateInfos = &queue;
    info.pEnabledFeatures = &enabled;
    CHECK(vkCreateDevice(gpu.physical, &info, nullptr, &gpu.device) == VK_SUCCESS);
    vkGetDeviceQueue(gpu.device, gpu.family, 0, &gpu.queue);
}

ProgramPtr program(const char* file, ShaderLimits limits) {
    Host host{};
    host.readResource = [](void*, const char* name, Receive receive, void* context) noexcept {
        std::ifstream input(name, std::ios::binary);
        if (!input) return false;
        const std::string data(std::istreambuf_iterator<char>(input), {});
        receive(context, data.data(), data.size(), 1);
        return true;
    };
    return MUST(loadShader(host, file, {}, true, limits));
}

void readback(VkCommandBuffer command, VkImage image, VkBuffer destination) {
    const VkImageMemoryBarrier ready{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER, nullptr,
        VK_ACCESS_MEMORY_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT,
        VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
        VK_QUEUE_FAMILY_IGNORED, VK_QUEUE_FAMILY_IGNORED, image, {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1}};
    vkCmdPipelineBarrier(command, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
                         0, 0, nullptr, 0, nullptr, 1, &ready);
    const VkBufferImageCopy region{0, 0, 0, {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}, {}, {size.width, size.height, 1}};
    vkCmdCopyImageToBuffer(command, image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, destination, 1, &region);
    const VkMemoryBarrier visible{VK_STRUCTURE_TYPE_MEMORY_BARRIER, nullptr, VK_ACCESS_TRANSFER_WRITE_BIT,
                                  VK_ACCESS_HOST_READ_BIT};
    vkCmdPipelineBarrier(command, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT,
                         0, 1, &visible, 0, nullptr, 0, nullptr);
}

std::vector<std::uint8_t> capture(const VulkanDevice& gpu, VkImage image, auto record) {
    const auto device = gpu.device;
    VkPhysicalDeviceMemoryProperties memory{};
    vkGetPhysicalDeviceMemoryProperties(gpu.physical, &memory);
    VkBuffer pixels{};
    VkDeviceMemory allocation{};
    MUST(createBuffer(device, memory, bytes, VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                       VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT, pixels, allocation));
    VkCommandPool pool{};
    const VkCommandPoolCreateInfo create{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO, nullptr, 0, gpu.family};
    CHECK(vkCreateCommandPool(device, &create, nullptr, &pool) == VK_SUCCESS);
    auto allocate = [&](VkCommandBufferLevel level) {
        VkCommandBuffer command{};
        const VkCommandBufferAllocateInfo info{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO, nullptr, pool, level, 1};
        CHECK(vkAllocateCommandBuffers(device, &info, &command) == VK_SUCCESS);
        return command;
    };
    auto primary = allocate(VK_COMMAND_BUFFER_LEVEL_PRIMARY);
    const VkCommandBufferBeginInfo start{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO, nullptr, 0, nullptr};
    CHECK(vkBeginCommandBuffer(primary, &start) == VK_SUCCESS);
    record(primary, allocate);
    readback(primary, image, pixels);
    CHECK(vkEndCommandBuffer(primary) == VK_SUCCESS);
    const VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO, nullptr, 0, nullptr, nullptr, 1, &primary, 0, nullptr};
    CHECK(vkQueueSubmit(gpu.queue, 1, &submit, VK_NULL_HANDLE) == VK_SUCCESS);
    CHECK(vkDeviceWaitIdle(device) == VK_SUCCESS);

    void* mapped{};
    CHECK(vkMapMemory(device, allocation, 0, bytes, 0, &mapped) == VK_SUCCESS);
    auto rgba = static_cast<const std::uint8_t*>(mapped);
    std::vector<std::uint8_t> result(rgba, rgba + bytes);
    vkUnmapMemory(device, allocation);
    vkDestroyCommandPool(device, pool, nullptr);
    vkDestroyBuffer(device, pixels, nullptr);
    vkFreeMemory(device, allocation, nullptr);
    return result;
}

VkFormat depthFormat(const VulkanDevice& gpu) {
    for (auto format : depthStencilFormats) {
        VkFormatProperties props{};
        vkGetPhysicalDeviceFormatProperties(gpu.physical, format, &props);
        if (props.optimalTilingFeatures & VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT) return format;
    }
    return VK_FORMAT_UNDEFINED;
}

std::shared_ptr<const TextureBatch> drawFrame(const VulkanDevice& gpu, Textures& textures, const char* file,
                                               float shift, const Asset<Texture>* texture = nullptr, bool dark = false) {
    const auto device = gpu.device;
    auto shader = program(file, textures.limits());
    const auto depth = depthFormat(gpu);
    CHECK(depth != VK_FORMAT_UNDEFINED);
    Pipeline pipeline(device);
    MUST(pipeline.init(color, textures.layout(), depth, samples, true));
    Attachment target, mask;
    MUST(target.create(gpu, size, color, samples, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT |
        VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT, VK_IMAGE_ASPECT_COLOR_BIT));
    MUST(mask.create(gpu, size, depth, samples, VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT, VK_IMAGE_ASPECT_DEPTH_BIT));
    const VkImageView views[]{target.view, mask.view};
    const VkFramebufferCreateInfo frame{VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO, nullptr, 0, pipeline.renderPass,
                                        2, views, size.width, size.height, 1};
    VkFramebuffer framebuffer{};
    CHECK(vkCreateFramebuffer(device, &frame, nullptr, &framebuffer) == VK_SUCCESS);

    const ModelVertex points[]{{-.6f, -.5f, 0, 0, 0, 1, 0, 0}, {.6f, -.5f, 0, 0, 0, 1, 1, 0},
                               {0, .8f, 0, 0, 0, 1, .5f, 1}};
    const std::uint32_t indices[]{0, 1, 2};
    const Model model{points, indices};
    auto mesh = MUST(Asset<Model>::take({"Model", sizeof(Model), alignof(Model), &model, 2}));
    const VertexStream stream{{shift, 0, 0, 1, shift, 0, 0, 1, shift, 0, 0, 1}, {3, 1}, 4, 3};
    MeshDraw scene{&mesh};
    scene.rowW[3] = 1;
    if (!shader->attributes.empty()) scene.stream = &stream;
    std::vector<std::uint32_t> words(shader->wordCount);
    for (const auto& field : shader->fields) {
        if (field.name == "weights") words[field.index + 2 * field.stride] = std::bit_cast<std::uint32_t>(1.f);
        if (field.name == "shift") words[field.index] = std::bit_cast<std::uint32_t>(shift);
        if (field.name == "opacity") words[field.index] = std::bit_cast<std::uint32_t>(1.f);
        if (field.name == "gain") words[field.index] = std::bit_cast<std::uint32_t>(.5f);
        if (field.name == "color") {
            words[field.index] = std::bit_cast<std::uint32_t>(.5f);
            words[field.index+1] = std::bit_cast<std::uint32_t>(1.f);
        }
        if (field.name == "factor") {
            words[field.index] = std::bit_cast<std::uint32_t>(.25f);
            words[field.index+1] = std::bit_cast<std::uint32_t>(.5f);
            words[field.index+3] = std::bit_cast<std::uint32_t>(1.f);
        }
    }
    ShaderDraw material{shader.get(), words, {}};
    std::array<Quad, 14> quads{};
    for (auto& q : std::span(quads).first(10)) {
        q.texture = texture;
        q.color = {.8f, .1f, .02f, 1};
        q.shader = &material;
        q.mesh = &scene;
        q.state.depthWrite = 1;
        q.state.depth = Compare::Always;
        q.state.stencil = Compare::Always;
        q.state.pass = StencilOp::Replace;
        q.state.reference = 4;
        q.state.colorMask = 0;
    }
    quads[1].state.reference = 5;
    quads[2].state.pass = StencilOp::Keep;
    quads[2].state.reference = 5;
    quads[2].state.stencil = Compare::Equal;
    quads[2].state.colorMask = 15;
    quads[3] = quads[2];
    quads[3].color = {0, 1, 0, 1};
    quads[3].state.reference = 6;
    quads[4].state.wireframe = gpu.wireframe;
    quads[4].state.cull = CullMode::Front;
    quads[4].state.clockwise = true;
    constexpr MaterialBlend modes[]{MaterialBlend::Alpha, MaterialBlend::Multiply, MaterialBlend::Screen,
        MaterialBlend::Premultiplied, MaterialBlend::Opaque, MaterialBlend::Additive};
    for (std::size_t i = 0; i < std::size(modes); ++i) quads[4 + i].blend = modes[i];
    quads[10].xy = {0, 0, 8, 0, 8, 8, 0, 8};
    quads[10].color = {1, 0, 0, 1};
    quads[11].xy = {4, 0, 12, 0, 12, 8, 4, 8};
    quads[11].color = {0, 0, 1, .5f};
    quads[12].triangle = true;
    quads[12].xy = {16, 0, 24, 0, 16, 8};
    quads[12].color = {0, 1, 0, 1};
    quads[13].triangle = true;
    quads[13].xy = {24, 0, 32, 0, 24, 8};
    quads[13].color = {0, 0, 1, 1};
    auto batch = MUST(textures.prepare(quads));
    CHECK(bool(batch->materialLayout(shader->version)) == shader->hasMaterialSet());
    Pipeline::Batch programs;
    MUST(pipeline.prepare(quads, *batch, programs));
    CHECK(programs.draws[0] == programs.draws[1] && programs.draws[0] != programs.draws[2]);
    CHECK(programs.draws[2] == programs.draws[3]);

    vulkan::SpriteStream sprites(gpu.device);
    SpritePacking packing;
    MUST(sprites.prepare(gpu.physical, quads, batch->descriptors(), {quads.size(), quads.size(), quads.size()}, packing));
    const auto runs = sprites.draws().runs();
    CHECK(runs.size() == 12 && runs[10].count == 2 && runs[11].count == 2 && runs[11].instance == 2);
    const auto captured = capture(gpu, target.image, [&](VkCommandBuffer primary, auto allocate) {
        auto secondary = allocate(VK_COMMAND_BUFFER_LEVEL_SECONDARY);
        MUST(recordBatch(secondary, pipeline, {size, framebuffer, {}}, programs,
                         {size, quads, *batch, sprites.buffer()}, runs));
        batch->upload(primary);
        VkClearValue clear[2]{};
        clear[1].depthStencil = {1, 0};
        const VkRenderPassBeginInfo begin{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO, nullptr, pipeline.renderPass,
                                          framebuffer, {{0, 0}, size}, 2, clear};
        vkCmdBeginRenderPass(primary, &begin, VK_SUBPASS_CONTENTS_SECONDARY_COMMAND_BUFFERS);
        vkCmdExecuteCommands(primary, 1, &secondary);
        vkCmdEndRenderPass(primary);
    });
    const auto* rgba = captured.data();
    unsigned count = 0, sum = 0;
    auto sample = [&](unsigned x) { return rgba + 4 * (size.width + x); };
    CHECK(sample(1)[0] == 255 && sample(1)[2] == 0);
    CHECK(std::abs(sample(5)[0] - 127) <= 1 && std::abs(sample(5)[2] - 128) <= 1);
    CHECK(sample(10)[0] == 0 && std::abs(sample(10)[3] - 128) <= 1);
    CHECK(sample(17)[1] == 255 && sample(23)[3] == 0 && sample(25)[2] == 255);
    for (unsigned i = 8 * size.width; i < size.width * size.height; ++i) {
        if (!rgba[4 * i + 3]) continue;
        sum += i % size.width;
        ++count;
    }
    CHECK(count > 3000 && count < 3400);
    const float center = static_cast<float>(sum) / count;
    CHECK(std::abs(center - (63.5f + (dark ? 0.f : shift * 64))) < .5f);
    if (shader->hull.spirv.empty()) {
        const auto* pixel = rgba + 4 * (64 * size.width + 64);
        if (!material.pushConstants().empty())
            CHECK(pixel[0] == 51 && pixel[1] >= 12 && pixel[1] <= 13 && pixel[2] == 0 && pixel[3] == 255);
        else CHECK((dark ? pixel[0] == 0 : pixel[0] > 200) && pixel[1] < 30 && pixel[2] < 10);
    }
    std::printf("%s: %u pixels, centroid %.3f\n", file, count, center);
    vkDestroyFramebuffer(device, framebuffer, nullptr);
    target.destroy(device);
    mask.destroy(device);
    return batch;
}

void draw(const VulkanDevice& gpu, const char* file, float shift) {
    Textures textures(gpu);
    MUST(textures.init());
    drawFrame(gpu, textures, file, shift);
}

void fullscreenOverlay(const VulkanDevice& gpu, bool masked) {
    const auto device = gpu.device;
    Textures textures(gpu);
    MUST(textures.init());
    Pipeline scene(device);
    MUST(scene.init(color, textures.layout(), depthFormat(gpu), samples, true, false));
    Attachment target;
    MUST(target.create(gpu, size, color, samples, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT |
        VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT, VK_IMAGE_ASPECT_COLOR_BIT));
    constexpr std::uint8_t background[]{0, 64, 96, 255};
    constexpr std::uint8_t texels[]{255, 0, 0, 255, 0, 255, 0, 255, 0, 0, 255, 255, 255, 255, 255, 255};
    const Texture sceneImage{1, 1, background}, atlas{2, 2, texels};
    auto input = MUST(Asset<Texture>::take({"Texture", sizeof(Texture), alignof(Texture), &sceneImage, 1}));
    auto image = MUST(Asset<Texture>::take({"Texture", sizeof(Texture), alignof(Texture), &atlas, 2}));
    const auto shader = program("push_constants", textures.limits());
    std::vector<std::uint32_t> words(shader->wordCount);
    for (const auto& field : shader->fields) {
        if (field.name == "gain" || field.name == "opacity") words[field.index] = std::bit_cast<std::uint32_t>(.5f);
        if (field.name == "color") {
            words[field.index] = std::bit_cast<std::uint32_t>(.5f);
            words[field.index + 1] = std::bit_cast<std::uint32_t>(1.f);
        }
    }
    ShaderDraw material{shader.get(), words, {}};
    CHECK(shader->hasMaterialSet() && !material.pushConstants().empty());
    std::vector<Quad> quads(6);
    quads[0].texture = &input;
    quads[1] = {.xy = {0, 0, 128, 0, 128, 128, 0, 128}, .color = {1, 0, 1, 1}, .overlayWindow = 1};
    quads[2] = {.xy = {8, 8, 56, 8, 56, 56, 8, 56}, .color = {1, 1, 1, 1}, .texture = &image,
                .filter = MaterialFilter::Nearest, .overlayWindow = 2, .triangle = true,
                .coordinates = {0, 255, 0, 0, 255, 0}};
    quads[3] = {.xy = {64, 8, 96, 8, 96, 40, 64, 40}, .color = {1, 1, 1, 1},
                .blend = MaterialBlend::Opaque, .shader = &material, .overlayWindow = 2};
    quads[4] = {.xy = {64, 48, 96, 48, 96, 80, 64, 80}, .color = {1, 0, 0, .5f},
                .blend = MaterialBlend::Additive, .overlayWindow = 2};
    quads[5] = quads[1];
    quads[5].overlayWindow = 3;
    if (masked) {
        Quad mask{.xy = {8, 80, 32, 80, 32, 112, 8, 112}, .overlayWindow = 2};
        mask.state.stencil = Compare::Always;
        mask.state.pass = StencilOp::Replace;
        mask.state.reference = 1;
        mask.state.colorMask = 0;
        Quad fill{.xy = {8, 80, 56, 80, 56, 112, 8, 112}, .color = {0, 1, 0, 1}, .overlayWindow = 2};
        fill.state.stencil = Compare::Equal;
        fill.state.reference = 1;
        quads.insert(quads.end() - 1, {mask, fill});
    }
    const auto batch = MUST(textures.prepare(quads));
    const auto ui = OverlayRange::select(std::span<const Quad>(quads), 2, [](const Quad& q) { return q.overlayWindow; });
    CHECK(ui.first == 2 && ui.end == quads.size() - 1);
    vulkan::SpriteStream sprites(device);
    SpritePacking packing;
    MUST(sprites.prepare(gpu.physical, quads, batch->descriptors(), ui, packing));
    const auto& draws = sprites.draws();
    const auto runs = draws.overlays();
    CHECK(runs.size() == ui.end - ui.first && draws.sprites() == runs.size() + 1);
    CHECK(vulkan::WindowPass::needsDepth(quads, runs) == masked);
    vulkan::WindowPass pass(gpu, size, color, masked ? depthFormat(gpu) : VK_FORMAT_UNDEFINED, 1);
    MUST(pass.init(textures.layout(), true));
    auto& overlayPipeline = pass.pipeline;
    MUST(overlayPipeline.ensureSprites());
    Pipeline::Batch overlayPrograms;
    const Pipeline::DrawRange ranges[]{{ui.first, ui.end}};
    MUST(overlayPipeline.prepare(quads, *batch, overlayPrograms, ranges));
    const DrawSource source{size, quads, *batch, sprites.buffer()};
    const auto overlay = [&](VkCommandBuffer cmd, VkExtent2D extent) {
        recordDraws(cmd, overlayPipeline, {extent, {}, {}}, overlayPrograms, source, runs);
    };
    Fullscreen effects(device);
    Fullscreen::Batch retained;
    const auto output = MUST(pass.output(0, target.view));
    CHECK(output.depth == masked && output.framebuffer == MUST(pass.output(0, target.view)).framebuffer);
    const auto rgba = capture(gpu, target.image, [&](VkCommandBuffer command, auto) {
        batch->upload(command);
        effects.begin({});
        MUST(effects.draw(command, scene, {}, {}, output, scene.layout, batch->descriptors().first(1), retained, overlay));
        effects.finish();
    });
    auto pixel = [&](unsigned x, unsigned y, std::array<int, 4> expected) {
        const auto* actual = rgba.data() + 4 * (size.width * y + x);
        for (unsigned i = 0; i < 4; ++i) {
            if (std::abs(actual[i] - expected[i]) <= 1) continue;
            std::fprintf(stderr, "Overlay (%u, %u) channel %u expected %d, got %d\n", x, y, i, expected[i], actual[i]);
            CHECK(false);
        }
    };
    pixel(14, 10, {0, 0, 255, 255});
    pixel(50, 12, {255, 0, 0, 255});
    pixel(50, 46, {0, 255, 0, 255});
    pixel(12, 48, {0, 64, 96, 255});
    pixel(72, 16, {64, 128, 0, 128});
    pixel(72, 56, {128, 64, 96, 255});
    if (masked) {
        pixel(12, 92, {0, 255, 0, 255});
        pixel(46, 92, {0, 64, 96, 255});
    }
    target.destroy(device);
}

void shadowTiles(const VulkanDevice& gpu) {
    Textures textures(gpu);
    MUST(textures.init());
    const ModelVertex points[]{{-.8f, -.8f}, {.8f, -.8f}, {0, .8f}};
    const std::uint32_t indices[]{0, 1, 2};
    const Model model{points, indices};
    ShadowPlan plan{1, 64, 2, 1};
    plan.models.push_back(MUST(Asset<Model>::take({"Model", sizeof(Model), alignof(Model), &model, 1})));
    auto caster = [&](float depth) {
        return ShadowDraw{0, {1, 0, 0, 0}, {0, 1, 0, 0}, {0, 0, 0, 1}, {0, 0, 0, depth}};
    };
    plan.tiles = {{1, {caster(-.1f), caster(.25f), caster(.75f)}}, {2, {caster(.5f)}}};
    const std::uint8_t data[]{0, 123, 45, 255};
    const Texture image{1, 1, data};
    auto asset = MUST(Asset<Texture>::take({"Texture", sizeof(Texture), alignof(Texture), &image, 2}));
    const Asset<Texture>* inputs[]{&asset, &asset, &asset};
    const auto shader = program("vk-vulkan_shadow", textures.limits());
    ShaderDraw material{shader.get(), {}, inputs, &plan};
    const Quad quads[]{{.xy = {0, 0, 128, 0, 128, 128, 0, 128}, .color = {1, 1, 1, 1}, .shader = &material}};

    Attachment target;
    MUST(target.create(gpu, size, color, samples, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT |
        VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT, VK_IMAGE_ASPECT_COLOR_BIT));
    vulkan::WindowPass pass(gpu, size, color, VK_FORMAT_UNDEFINED, 1);
    MUST(pass.init(textures.layout(), true));
    const auto output = MUST(pass.output(0, target.view));
    vulkan::SpriteStream sprites(gpu.device);
    SpritePacking packing;
    const auto render = [&](bool changed, int left, int right) {
        const auto batch = MUST(textures.prepare(quads));
        CHECK(batch->shadows().dirty == changed);
        CHECK(textures.memory().targets >= plan.side * plan.side * 2 * 2);
        Pipeline::Batch programs;
        MUST(pass.pipeline.prepare(quads, *batch, programs));
        MUST(sprites.prepare(gpu.physical, quads, batch->descriptors(), {1, 1, 1}, packing));
        const auto rgba = capture(gpu, target.image, [&](VkCommandBuffer cmd, auto) {
            batch->upload(cmd);
            if (changed) batch->shadows().record(cmd);
            VkClearValue clear{};
            const VkRenderPassBeginInfo begin{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO, nullptr, output.pass,
                output.framebuffer, {{0, 0}, size}, 1, &clear};
            vkCmdBeginRenderPass(cmd, &begin, VK_SUBPASS_CONTENTS_INLINE);
            recordDraws(cmd, pass.pipeline, {size, {}, {}}, programs, {size, quads, *batch, sprites.buffer()},
                        sprites.draws().runs());
            vkCmdEndRenderPass(cmd);
        });
        const auto sample = [&](unsigned x, int expected) {
            const auto* pixel = rgba.data() + 4 * (64 * size.width + x);
            CHECK(std::abs(pixel[0] - expected) <= 1 && pixel[1] == 123 && pixel[2] == 45);
        };
        sample(32, left);
        sample(96, right);
        sample(1, 255);
    };
    render(true, 64, 128);
    render(false, 64, 128);
    plan.tiles[0].draws.clear(); // Unchanged version must keep the previous depth.
    plan.tiles[1] = {3, {caster(.75f)}};
    render(true, 64, 191);
    plan.tiles[1] = {4, {}};
    render(true, 64, 255);
    plan.side = 32;
    render(true, 255, 255);
    const std::uint8_t pixels[]{255,255,255,0, 255,255,255,255};
    const Texture leaves{2,1,pixels};
    auto mask = MUST(Asset<Texture>::take({"Texture", sizeof(Texture), alignof(Texture), &leaves, 3}));
    plan.masks.push_back({mask, MaterialFilter::Nearest, {.25f,0,0,0}, {1,.5f}});
    auto leaf = caster(.25f);
    leaf.mask = 1;
    plan.tiles[0] = {5, {caster(.75f),leaf}};
    plan.tiles[1] = {6, {leaf,caster(.5f)}};
    render(true, 191, 128); // Transparent texel preserves geometry behind the leaf.
    render(false, 191, 128);
    plan.masks.front().uv[0] = .75f;
    plan.tiles[0].version = 7;
    plan.tiles[1].version = 8;
    render(true, 64, 64);
    plan.masks.front().alpha[0] = .25f;
    plan.tiles[0].version = 9;
    plan.tiles[1].version = 10;
    render(true, 191, 128);
    // Two poses share one immutable stream. Move only the palette, exercise
    // both depth variants, then reuse the atlas without updating its UBOs.
    auto stream=std::make_shared<VertexStream>();
    stream->widths={4,4};
    stream->stride=8;
    stream->version=4;
    stream->skinJoints=1;
    for (unsigned i=0;i<3;++i) stream->data.insert(stream->data.end(),{0,0,0,0,1,0,0,0});
    plan.skins.push_back({stream,{1,0,0,0, 0,1,0,0, 0,0,1,0}});
    plan.skins.push_back({stream,{1,0,0,1, 0,1,0,0, 0,0,1,0}});
    auto solid=caster(.25f);
    solid.skin=1;
    leaf.skin=2;
    plan.masks.front().alpha[0]=1;
    plan.tiles[0]={11,{solid,leaf}};
    plan.tiles[1]={12,{leaf,caster(.5f)}};
    render(true,64,128);
    render(false,64,128);
    plan.skins[0].rows[3]=1;
    plan.skins[1].rows[3]=0;
    plan.tiles[0]={13,{solid}};
    plan.tiles[1].version=14;
    render(true,255,64);
    render(false,255,64);
    MUST(textures.prepare({}));
    CHECK(!textures.memory().targets);
    target.destroy(gpu.device);
}

void windowCommands(const VulkanDevice& gpu) {
    Textures textures(gpu);
    MUST(textures.init());
    vulkan::WindowCommands cache;
    vulkan::SpriteStream stream(gpu.device);
    SpritePacking packing;
    std::vector<Quad> quads(2);
    for (auto& quad : quads) quad.overlayWindow = 1;
    std::array<float, 4> background{};
    const auto plan = [&](unsigned image = 0, bool simple = true) {
        const auto batch = MUST(textures.prepare(quads));
        MUST(stream.prepare(gpu.physical, quads, batch->descriptors(), {0, 0, quads.size()}, packing));
        return cache.select(simple, quads, stream, *batch, background, 2, image);
    };
    CHECK(!plan().reusable); // Initial texture transfer.
    CHECK(plan().reset);
    VkCommandPool pool{};
    const VkCommandPoolCreateInfo create{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO, nullptr, 0, gpu.family};
    CHECK(vkCreateCommandPool(gpu.device, &create, nullptr, &pool) == VK_SUCCESS);
    VkCommandBuffer commands[2]{};
    const VkCommandBufferAllocateInfo allocate{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO, nullptr,
                                                pool, VK_COMMAND_BUFFER_LEVEL_PRIMARY, 2};
    CHECK(vkAllocateCommandBuffers(gpu.device, &allocate, commands) == VK_SUCCESS);
    cache.store(0, commands[0]);
    const auto other = plan(1);
    CHECK(!other.reset && !other.recorded); // New framebuffer, same pool.
    cache.store(1, commands[1]);
    quads[1].color[2] = 1;
    CHECK(plan().recorded == commands[0]);
    CHECK(plan(1).recorded == commands[1]);
    quads[1].triangle = true;
    const auto changed = plan();
    CHECK(changed.reset && !changed.recorded && !plan(1).recorded);
    vkDestroyCommandPool(gpu.device, pool, nullptr);
    quads[0].filter = MaterialFilter::Nearest;
    CHECK(plan().reset);
    quads[0].blend = MaterialBlend::Additive;
    CHECK(plan().reset);
    background[0] = 1;
    CHECK(plan().reset);
    quads.resize(10, quads[0]);
    CHECK(plan().reset);
    CHECK(!plan().reset);
    CHECK(!plan(0, false).reusable);
    CHECK(plan().reset);
    quads[0].state.stencil = Compare::Always;
    CHECK(!plan().reusable);
    quads[0].state = {};
    CHECK(plan().reset);
    cache.clear();
    CHECK(plan().reset);
}

void drawBoundaries() {
    vulkan::DrawList list;
    std::array<Quad, 3> quads{};
    std::array<VkDescriptorSet, 3> images{};
    CHECK(!list.build(quads, {}));
    MUST(list.build(quads, images));
    CHECK(list.runs().size() == 1 && list.sprites() == 3 && list.runs()[0].count == 3);
    CHECK(!list.offset(1) && list.offset(0) == 0 && list.offset(3) == 1 && !list.offset(4));
    auto split = [&](auto set) {
        quads[1] = {};
        set(quads[1]);
        MUST(list.build(quads, images));
        CHECK(list.runs().size() == 3 && list.offset(1) == 1 && list.offset(2) == 2);
    };
    split([](Quad& q) { q.state.reference = 3; });
    split([](Quad& q) { q.blend = MaterialBlend::Additive; });
    split([](Quad& q) { q.triangle = true; });
    split([](Quad& q) { q.overlayWindow = 1; });
    split([](Quad& q) { q.pass = 1; });
    ShaderDraw material{};
    split([&](Quad& q) { q.shader = &material; });
    MeshDraw mesh{};
    split([&](Quad& q) { q.mesh = &mesh; });
    CHECK(list.sprites() == 2 && list.runs().back().instance == 1);
    for (auto& quad : quads) quad = {.shader = &material};
    MUST(list.build(quads, images));
    CHECK(list.runs().size() == 3 && list.sprites() == 3);
}

void windowDraws() {
    std::array<Quad, 9> quads{};
    std::array<VkDescriptorSet, 9> images{};
    MeshDraw mesh{};
    quads[1].mesh = &mesh;
    for (std::size_t i = 3; i < quads.size(); ++i) quads[i].overlayWindow = (i - 3) / 2 + 1;
    vulkan::DrawList list;
    for (WindowId window : {1, 2, 3, 4}) {
        const auto ui = OverlayRange::select(std::span<const Quad>(quads), window,
                                             [](const Quad& q) { return q.overlayWindow; });
        MUST(list.build(quads, images, ui));
        CHECK(list.offset(ui.sceneEnd) == 3 && list.offset(ui.first) == 3);
        CHECK(list.offset(ui.end) == list.runs().size());
        if (window == 4) {
            CHECK(list.overlays().empty() && list.sprites() == 2);
        } else {
            CHECK(list.overlays().size() == 1 && list.sprites() == 4);
            const auto run = list.overlays().front();
            CHECK(run.first == ui.first && run.instance == 2 && run.count == 2);
        }
    }
    MUST(list.build(quads, images, {0, 5, 7}));
    CHECK(list.overlays().size() == 1 && list.overlays().front().instance == 0);
    CHECK(!list.build(quads, images, {4, 3, 7}));
    CHECK(!list.build(quads, images, {3, 8, 7}));
    CHECK(!list.build(quads, images, {3, 5, 10}));
    CHECK(list.runs().empty() && list.overlays().empty() && list.sprites() == 0);
}

void spriteGrouping() {
    Quad a{}, b{};
    b.xy = {1, 2, 3, 4, 5, 6, 7, 8};
    b.color = {1, 0, 0, .5f};
    b.uv = {.25f, .125f, .5f, .25f};
    CHECK(compatibleSprites(a, b, 7, 7));
    CHECK(!compatibleSprites(a, b, 7, 8));
    b.state.wireframe = true;
    CHECK(!compatibleSprites(a, b, 7, 7));
    b.state = a.state;
    const SpriteInstance rect(b);
    CHECK(rect.xy == b.xy && rect.uv == b.uv && rect.color == b.color);
    b.triangle = true;
    b.coordinates = {0, 0, 255, 0, 0, 255};
    CHECK(!compatibleSprites(a, b, 7, 7));
    const SpriteInstance triangle(b);
    CHECK((triangle.uv == std::array<float, 4>{.25f, .125f, .75f, .125f}));
    CHECK((triangle.xy == std::array<float, 8>{1, 2, 3, 4, 5, 6, .25f, .375f}));
    a.triangle = true;
    std::array<std::uint32_t, 1> left{12}, right{12};
    ShaderDraw x{.words = left}, y{.words = right};
    auto equal = [](const ShaderDraw& x, const ShaderDraw& y) { return std::ranges::equal(x.words, y.words); };
    a.shader = &x;
    CHECK(!compatibleSprites(a, b, 7, 7, equal));
    b.shader = &y;
    CHECK(!compatibleSprites(a, b, 7, 7));
    CHECK(compatibleSprites(a, b, 7, 7, equal));
    right[0] = 13;
    CHECK(!compatibleSprites(a, b, 7, 7, equal));
    right[0] = 12;
    b.pass = 1;
    CHECK(!compatibleSprites(a, b, 7, 7, equal));
}

void poolLimits() {
    vulkan::ReusePool<unsigned> pool(12, 2);
    auto any = [](unsigned) { return true; };
    auto held = std::make_shared<unsigned>(4);
    pool.retain(held, 4);
    CHECK(!pool.take(any));
    pool.retain(std::make_shared<unsigned>(8), 8);
    held.reset();
    CHECK(*pool.take(any) == 4);
    pool.retain(std::make_shared<unsigned>(6), 6);
    CHECK(!pool.take([](unsigned n) { return n == 8; }));
    pool.retain(std::make_shared<unsigned>(13), 13);
    CHECK(*pool.take(any) == 6);
    CHECK(!pool.take(any));
    for (unsigned i = 1; i <= 3; ++i) pool.retain(std::make_shared<unsigned>(i), i);
    CHECK(!pool.take([](unsigned n) { return n == 1; }));
    using Clock = std::chrono::steady_clock;
    for (unsigned frame = 1; frame <= 120; ++frame)
        pool.advance(Clock::time_point{} + std::chrono::microseconds(100 * frame));
    CHECK(pool.take(any));
    pool.advance(Clock::time_point{} + std::chrono::milliseconds(150));
    CHECK(!pool.take(any));
}

void reuse(const VulkanDevice& gpu) {
    Textures textures(gpu);
    MUST(textures.init());
    auto render = [&](unsigned version, unsigned width, bool dark) {
        std::vector<std::uint8_t> data(width * 4, 255);
        if (dark) for (unsigned i = 0; i < width; ++i) data[4 * i] = 0;
        const Texture texture{width, 1, data};
        auto asset = MUST(Asset<Texture>::take({"Texture", sizeof(Texture), alignof(Texture), &texture, version}));
        return drawFrame(gpu, textures, "vk-vulkan_vertex", -.1f, &asset, dark);
    };
    auto held = render(10, 4, false);
    const auto image = held->descriptors()[0];
    const auto material = held->material(0).set;
    CHECK(render(11, 8, false)->descriptors()[0] != image);
    CHECK(render(12, 4, false)->descriptors()[0] != image);
    held.reset();
    auto updated = render(13, 4, true);
    CHECK(updated->descriptors()[0] == image);
    CHECK(updated->material(0).set == material);
    CHECK(render(13, 4, true)->descriptors()[0] == image);
}

#include "TemporalResolveTests.hpp"
#include "GpuParticlesTests.hpp"
#include "VulkanIndexed.hpp"
#include "VulkanResources.hpp"
#include "VulkanTextureStreaming.hpp"

}

int main(int argc, char** argv) {
    if (argc == 2 && std::string_view(argv[1]) == "--texture-bench") return streamed::benchmark();
    const bool grouped = argc == 2 && std::string_view(argv[1]) == "--bindless-grouped";
    const bool visibility = argc == 2 && std::string_view(argv[1]) == "--visibility-bench";
    const bool compute = argc == 2 && std::string_view(argv[1]) == "--compute-bench";
    const bool benchmark = grouped || visibility || compute || (argc == 2 && std::string_view(argv[1]) == "--bindless-bench");
    indexed::exercise(benchmark, grouped, visibility, compute);
    if (benchmark) return 0;
    spriteGrouping();
    resources::ranges();
    resources::instances<sizeof(SpriteInstance)>();
    resources::instances<sizeof(MeshInstance)>();
    drawBoundaries();
    windowDraws();
    poolLimits();
    VkInstance instance{};
    VkInstanceCreateInfo create{};
    create.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
    CHECK(vkCreateInstance(&create, nullptr, &instance) == VK_SUCCESS);
    {
        VulkanDevice gpu;
        open(instance, gpu);
        streamed::exercise(gpu);
        resources::pool(gpu);
        resources::cache(gpu);
        windowCommands(gpu);
        fullscreenOverlay(gpu, false);
        fullscreenOverlay(gpu, true);
        reuse(gpu);
        draw(gpu, "vk-vulkan_vertex", -.1f);
        draw(gpu, "push_constants", 0);
        draw(gpu, "push_only", 0);
        if (gpu.geometry) draw(gpu, "vk-stages", .1f);
        if (gpu.tessellation) draw(gpu, "vk-patch", 0);
    }
    vkDestroyInstance(instance, nullptr);
}
