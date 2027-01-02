#include <Alpha/Engine/Particles.hpp>
#include <Alpha/Renderer/Vulkan/ForwardPlus.hpp>
#include <Alpha/Renderer/Vulkan/GpuParticles.hpp>
#include <Alpha/Renderer/Vulkan/TemporalResolve.hpp>
#include <cstdio>
#include <cstring>

using namespace Alpha::Engine;
using namespace Alpha::Engine::Render::vulkan;

// The application owns its Vulkan objects. No window or engine runtime is
// needed to run compute passes, including in a headless integration test.
struct Context {
    Context() = default;
    Context(const Context&) = delete;
    Context& operator=(const Context&) = delete;
    VkInstance instance{};
    VkPhysicalDevice physical{};
    VkDevice device{};
    VkQueue queue{};
    VkCommandPool commands{};
    VkCommandBuffer cmd{};
    VkDescriptorPool pool{};

    ~Context() {
        if (device) {
            vkDestroyDescriptorPool(device, pool, nullptr);
            vkDestroyCommandPool(device, commands, nullptr);
            vkDestroyDevice(device, nullptr);
        }
        if (instance) vkDestroyInstance(instance, nullptr);
    }

    Status open() {
        const VkInstanceCreateInfo info{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
        if (vkCreateInstance(&info, nullptr, &instance) != VK_SUCCESS) return fail("Vulkan unavailable");
        std::uint32_t count{};
        if (vkEnumeratePhysicalDevices(instance, &count, nullptr) != VK_SUCCESS || !count)
            return fail("No Vulkan device");
        std::vector<VkPhysicalDevice> devices(count);
        if (vkEnumeratePhysicalDevices(instance, &count, devices.data()) != VK_SUCCESS)
            return fail("Device enumeration failed");
        for (auto adapter : devices) {
            vkGetPhysicalDeviceQueueFamilyProperties(adapter, &count, nullptr);
            std::vector<VkQueueFamilyProperties> queues(count);
            vkGetPhysicalDeviceQueueFamilyProperties(adapter, &count, queues.data());
            for (unsigned i = 0; i < count; ++i) {
                constexpr auto needed = VK_QUEUE_GRAPHICS_BIT | VK_QUEUE_COMPUTE_BIT;
                if ((queues[i].queueFlags & needed) != needed) continue;
                physical = adapter;
                const float priority = 1;
                const VkDeviceQueueCreateInfo request{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO, nullptr, 0, i, 1, &priority};
                const VkDeviceCreateInfo create{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO, nullptr, 0, 1, &request};
                if (vkCreateDevice(adapter, &create, nullptr, &device) != VK_SUCCESS) return fail("Device creation failed");
                vkGetDeviceQueue(device, i, 0, &queue);
                const VkCommandPoolCreateInfo commandPool{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO, nullptr, 0, i};
                if (vkCreateCommandPool(device, &commandPool, nullptr, &commands) != VK_SUCCESS)
                    return fail("Command pool creation failed");
                const VkCommandBufferAllocateInfo allocate{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO, nullptr,
                                                            commands, VK_COMMAND_BUFFER_LEVEL_PRIMARY, 1};
                if (vkAllocateCommandBuffers(device, &allocate, &cmd) != VK_SUCCESS) return fail("No command buffer");
                const VkDescriptorPoolSize buffers{VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 5};
                const VkDescriptorPoolCreateInfo descriptors{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO, nullptr,
                                                             0, 2, 1, &buffers};
                return Render::check(vkCreateDescriptorPool(device, &descriptors, nullptr, &pool), "Descriptor pool");
            }
        }
        return fail("No graphics queue with compute support");
    }
};

Status run(const Context& app) {
    const auto device = app.device;
    const auto cmd = app.cmd;
    VkPhysicalDeviceProperties properties{};
    VkPhysicalDeviceMemoryProperties memory{};
    vkGetPhysicalDeviceProperties(app.physical, &properties);
    vkGetPhysicalDeviceMemoryProperties(app.physical, &memory);
    constexpr VkExtent2D view{32, 16};
    constexpr LightTiles tiles(view.width, view.height, 2);
    const ForwardPlus::Sphere sources[]{ForwardPlus::Sphere::directional(), {-8, 0, 8, 1}};
    MappedBuffer spheres(device), masks(device), sprites(device);
    constexpr auto storage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT;
    if (auto s = spheres.reserve(memory, sizeof(sources), storage); !s) return s;
    if (auto s = masks.reserve(memory, tiles.maskBytes(), storage); !s) return s;
    if (auto s = sprites.reserve(memory, sizeof(GpuParticles::Sprite), storage | VK_BUFFER_USAGE_VERTEX_BUFFER_BIT); !s)
        return s;
    std::memcpy(spheres.data(), sources, sizeof(sources));
    ForwardPlus lights(device);
    ForwardPlus::Bindings lighting;
    if (auto s = lights.init(properties.limits, view, 2); !s) return s;
    if (auto s = lights.bind(lighting, app.pool, {spheres.buffer(), spheres.capacity()},
                             {masks.buffer(), masks.capacity()}); !s) return s;
    GpuParticles particles(app.physical, device);
    GpuParticles::Slot sparks(device);
    if (auto s = particles.init(1); !s) return s;
    if (auto s = particles.bind(sparks, app.pool, sprites.buffer(), sprites.capacity()); !s) return s;
    const VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    if (vkBeginCommandBuffer(cmd, &begin) != VK_SUCCESS) return fail("Cannot record commands");
    if (auto s = lights.record(cmd, lighting, 2, 1); !s) return s;
    const ParticleEmitter emitter{.rate=0, .life=1, .speed=0, .gravity=16, .startSize=4, .endSize=4, .burst=1};
    if (auto s = particles.simulate(cmd, sparks, emitter, .5, 8, 8); !s) return s;

    // Readback is for this test only. A renderer can consume the light masks
    // and draw the emitted sprite buffer directly in its graphics pass.
    const VkMemoryBarrier read{VK_STRUCTURE_TYPE_MEMORY_BARRIER, nullptr, VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_HOST_READ_BIT};
    vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_HOST_BIT,
                         0, 1, &read, 0, nullptr, 0, nullptr);
    if (vkEndCommandBuffer(cmd) != VK_SUCCESS) return fail("Cannot finish commands");
    const VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO, nullptr, 0, nullptr, nullptr, 1, &cmd};
    if (vkQueueSubmit(app.queue, 1, &submit, {}) != VK_SUCCESS || vkQueueWaitIdle(app.queue) != VK_SUCCESS)
        return fail("Compute submission failed");
    std::uint32_t words[2]{};
    GpuParticles::Sprite result{};
    std::memcpy(words, masks.data(), sizeof(words));
    std::memcpy(&result, sprites.data(), sizeof(result));
    if (words[0] != 3 || words[1] != 1 || result.xy[0] != 6 || result.xy[1] != 8)
        return fail("Unexpected lighting or particle position");
    std::printf("%s produced two light masks and a sprite at (8, 10)\n", properties.deviceName);
    return {};
}

int main() {
    Context app;
    auto status = app.open();
    if (status) status = run(app);
    if (!status) std::fprintf(stderr, "%s\n", status.error().c_str());
    return status ? 0 : 1;
}
