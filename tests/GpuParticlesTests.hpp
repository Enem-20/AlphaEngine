#pragma once

void checkGpuParticles(const VulkanDevice& gpu) {
    constexpr unsigned capacity = 4097; // Exercise the second stride of the compute kernel.
    static_assert(sizeof(vulkan::GpuParticles::Sprite) == sizeof(SpriteInstance));
    vulkan::GpuParticles particles(gpu.physical, gpu.device, gpu.pipelineCache.get());
    CHECK_ERROR(particles.init(0));
    MUST(particles.init(capacity));
    vulkan::GpuParticles::Slot slot(gpu.device);
    VkPhysicalDeviceMemoryProperties memory{};
    vkGetPhysicalDeviceMemoryProperties(gpu.physical, &memory);
    vulkan::MappedBuffer sprites(gpu.device);
    MUST(sprites.reserve(memory, capacity * sizeof(SpriteInstance),
                         VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_VERTEX_BUFFER_BIT));
    VkDescriptorPool descriptors{};
    const VkDescriptorPoolSize resources{VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 2};
    const VkDescriptorPoolCreateInfo create{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO, nullptr, 0, 1, 1, &resources};
    CHECK(vkCreateDescriptorPool(gpu.device, &create, nullptr, &descriptors) == VK_SUCCESS);
    CHECK_ERROR(particles.bind(slot, descriptors, sprites.buffer(), sprites.capacity() - 1));
    MUST(particles.bind(slot, descriptors, sprites.buffer(), sprites.capacity()));

    Textures textures(gpu);
    MUST(textures.init());
    Attachment target;
    MUST(target.create(gpu, size, color, samples, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT |
        VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT, VK_IMAGE_ASPECT_COLOR_BIT));
    vulkan::WindowPass pass(gpu, size, color, depthFormat(gpu), 1);
    MUST(pass.init(textures.layout(), true));
    MUST(pass.pipeline.ensureSprites());
    const auto framebuffer = MUST(pass.output(0, target.view)).framebuffer;
    const Quad white{};
    ParticleEmitter spec{.rate=0, .life=1, .speed=0, .gravity=128, .wind=64, .startSize=10, .endSize=6,
                         .burst=1, .startColor=0xff0000, .endColor=0x0000ff};
    const auto render = [&](double seconds, unsigned count, unsigned seed = 1, TemporalFrame* temporal = nullptr) {
        auto material = MUST(textures.prepare(std::span(&white, 1), false));
        return capture(gpu, temporal ? temporal->output.image : target.image, [&](VkCommandBuffer cmd, auto) {
            material->upload(cmd);
            CHECK_ERROR(particles.simulate(cmd, slot, spec, -1, 32, 32));
            MUST(particles.simulate(cmd, slot, spec, seconds, 32, 32, seed));
            CHECK(slot.count() == count);
            VkClearValue clear[2]{};
            clear[1].depthStencil = {1, 0};
            const VkRenderPassBeginInfo begin{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO, nullptr,
                                               pass.pipeline.renderPass, framebuffer, {{0, 0}, size}, 2, clear};
            vkCmdBeginRenderPass(cmd, &begin, VK_SUBPASS_CONTENTS_INLINE);
            const VkViewport viewport{0, 0, float(size.width), float(size.height), 0, 1};
            const VkRect2D scissor{{0, 0}, size};
            vkCmdSetViewport(cmd, 0, 1, &viewport);
            vkCmdSetScissor(cmd, 0, 1, &scissor);
            const vulkan::GpuParticles::Draw draw{pass.pipeline.sprite(std::to_underlying(MaterialBlend::Alpha)),
                                                   pass.pipeline.layout, material->descriptors().front()};
            MUST(particles.draw(cmd, slot, draw, size));
            vkCmdEndRenderPass(cmd);
            if (temporal) MUST(temporal->pass.record(cmd, temporal->bindings, .5f));
            const VkMemoryBarrier read{VK_STRUCTURE_TYPE_MEMORY_BARRIER, nullptr,
                                       VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_HOST_READ_BIT};
            vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_HOST_BIT,
                                 0, 1, &read, 0, nullptr, 0, nullptr);
        });
    };
    const auto pixel = [](unsigned x, unsigned y) { return (y * size.width + x) * 4; };
    const auto start = render(0, 1);
    CHECK(start[pixel(32, 32)] == 255 && start[pixel(32, 32) + 2] == 0);
    CHECK(start[pixel(27, 32)] == 255 && start[pixel(26, 32)] == 0);
    const auto middle = render(.5, 1);
    CHECK(middle[pixel(32, 32)] == 0 && middle[pixel(35, 48)] == 0);
    CHECK(std::abs(int(middle[pixel(40, 48)]) - 128) <= 1);
    CHECK(std::abs(int(middle[pixel(40, 48) + 2]) - 128) <= 1);
    const auto ended = render(1, 0);
    CHECK(std::ranges::all_of(ended, [](auto byte) { return !byte; }));
    CHECK(render(.5, 1) == middle);
    checkTemporalResolve(gpu, target.view, render);
    spec.rate = 8;
    spec.speed = 64;
    const auto stream = render(.5, 5);
    CHECK(render(.5, 5) == stream && render(.5, 5, UINT32_MAX) != stream);
    render(1, 8);
    spec.burst = 2 * capacity;
    render(0, capacity);
    std::array<float, 16> last{};
    std::memcpy(last.data(), sprites.data() + sprites.capacity() - sizeof(last), sizeof(last));
    CHECK(last[0] == 27 && last[1] == 27 && last[4] == 37 && last[5] == 37 && last[8] == 1);
    pass.clearTargets();
    target.destroy(gpu.device);
    vkDestroyDescriptorPool(gpu.device, descriptors, nullptr);
}
