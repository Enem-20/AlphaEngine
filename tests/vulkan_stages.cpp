#include "Check.hpp"
#include "vulkan/Attachment.hpp"
#include "vulkan/Record.hpp"

#include <bit>
#include <fstream>

using namespace Alpha::Engine;
using namespace Alpha::Engine::Render;

namespace {

constexpr VkExtent2D size{128, 128};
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
        VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT,
        VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
        VK_QUEUE_FAMILY_IGNORED, VK_QUEUE_FAMILY_IGNORED, image, {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1}};
    vkCmdPipelineBarrier(command, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
                         0, 0, nullptr, 0, nullptr, 1, &ready);
    const VkBufferImageCopy region{0, 0, 0, {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}, {}, {size.width, size.height, 1}};
    vkCmdCopyImageToBuffer(command, image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, destination, 1, &region);
    const VkMemoryBarrier visible{VK_STRUCTURE_TYPE_MEMORY_BARRIER, nullptr, VK_ACCESS_TRANSFER_WRITE_BIT,
                                  VK_ACCESS_HOST_READ_BIT};
    vkCmdPipelineBarrier(command, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT,
                         0, 1, &visible, 0, nullptr, 0, nullptr);
}

void draw(const VulkanDevice& gpu, const char* file, float shift) {
    const auto device = gpu.device;
    Textures textures(gpu);
    MUST(textures.init());
    auto shader = program(file, textures.limits());
    VkFormat depth{};
    for (auto format : depthStencilFormats) {
        VkFormatProperties props{};
        vkGetPhysicalDeviceFormatProperties(gpu.physical, format, &props);
        if (props.optimalTilingFeatures & VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT) {
            depth = format;
            break;
        }
    }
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
    std::array<Quad, 10> quads{};
    for (auto& q : quads) {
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
    auto batch = MUST(textures.prepare(quads));
    CHECK(bool(batch->materialLayout(shader->version)) == shader->hasMaterialSet());
    Pipeline::Batch programs;
    MUST(pipeline.prepare(quads, *batch, programs));
    CHECK(programs.draws[0] == programs.draws[1] && programs.draws[0] != programs.draws[2]);
    CHECK(programs.draws[2] == programs.draws[3]);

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
    auto secondary = allocate(VK_COMMAND_BUFFER_LEVEL_SECONDARY);
    MUST(recordBatch(secondary, pipeline, {size, framebuffer, {}}, size, quads, *batch, programs, 0));
    const VkCommandBufferBeginInfo start{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO, nullptr, 0, nullptr};
    CHECK(vkBeginCommandBuffer(primary, &start) == VK_SUCCESS);
    batch->upload(primary);
    VkClearValue clear[2]{};
    clear[1].depthStencil = {1, 0};
    const VkRenderPassBeginInfo begin{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO, nullptr, pipeline.renderPass,
                                      framebuffer, {{0, 0}, size}, 2, clear};
    vkCmdBeginRenderPass(primary, &begin, VK_SUBPASS_CONTENTS_SECONDARY_COMMAND_BUFFERS);
    vkCmdExecuteCommands(primary, 1, &secondary);
    vkCmdEndRenderPass(primary);
    readback(primary, target.image, pixels);
    CHECK(vkEndCommandBuffer(primary) == VK_SUCCESS);
    const VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO, nullptr, 0, nullptr, nullptr, 1, &primary, 0, nullptr};
    CHECK(vkQueueSubmit(gpu.queue, 1, &submit, VK_NULL_HANDLE) == VK_SUCCESS);
    CHECK(vkDeviceWaitIdle(device) == VK_SUCCESS);

    void* mapped{};
    CHECK(vkMapMemory(device, allocation, 0, bytes, 0, &mapped) == VK_SUCCESS);
    auto rgba = static_cast<const std::uint8_t*>(mapped);
    unsigned count = 0, sum = 0;
    for (unsigned i = 0; i < size.width * size.height; ++i) {
        if (!rgba[4 * i + 3]) continue;
        sum += i % size.width;
        ++count;
    }
    CHECK(count > 3000 && count < 3400);
    const float center = static_cast<float>(sum) / count;
    CHECK(std::abs(center - (63.5f + shift * 64)) < .5f);
    if (shader->hull.spirv.empty()) {
        const auto* pixel = rgba + 4 * (64 * size.width + 64);
        if (!material.pushConstants().empty())
            CHECK(pixel[0] == 51 && pixel[1] >= 12 && pixel[1] <= 13 && pixel[2] == 0 && pixel[3] == 255);
        else CHECK(pixel[0] > 200 && pixel[1] < 30 && pixel[2] < 10);
    }
    std::printf("%s: %u pixels, centroid %.3f\n", file, count, center);
    vkUnmapMemory(device, allocation);
    vkDestroyCommandPool(device, pool, nullptr);
    vkDestroyBuffer(device, pixels, nullptr);
    vkFreeMemory(device, allocation, nullptr);
    vkDestroyFramebuffer(device, framebuffer, nullptr);
    target.destroy(device);
    mask.destroy(device);
}

}

int main() {
    VkInstance instance{};
    VkInstanceCreateInfo create{};
    create.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
    CHECK(vkCreateInstance(&create, nullptr, &instance) == VK_SUCCESS);
    {
        VulkanDevice gpu;
        open(instance, gpu);
        draw(gpu, "vk-vulkan_vertex", -.1f);
        draw(gpu, "push_constants", 0);
        draw(gpu, "push_only", 0);
        if (gpu.geometry) draw(gpu, "vk-stages", .1f);
        if (gpu.tessellation) draw(gpu, "vk-patch", 0);
    }
    vkDestroyInstance(instance, nullptr);
}
