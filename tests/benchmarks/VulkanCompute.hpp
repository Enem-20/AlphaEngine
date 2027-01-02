#pragma once

// GPU timestamps cover the dispatch and barriers. Initialization, graphics
// rendering, command recording and CPU/GPU waits are outside the measurement.
void benchmarkCompute(const VulkanDevice& gpu, const VkPhysicalDeviceProperties& properties) {
    if (!gpu.compute || !gpu.timestampBits) {
        std::puts("Compute queue with timestamps unavailable");
        return;
    }
    const auto device = gpu.device;
    auto measure = [&](const char* label, auto record) {
        constexpr unsigned samples = 200, warmup = 32;
        Commands commands(gpu);
        const auto cmd = commands.cmd;
        VkQueryPool pool{};
        const VkQueryPoolCreateInfo create{VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO, nullptr,
                                            0, VK_QUERY_TYPE_TIMESTAMP, samples + 1};
        CHECK(vkCreateQueryPool(device, &create, nullptr, &pool) == VK_SUCCESS);
        const VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
        CHECK(vkBeginCommandBuffer(cmd, &begin) == VK_SUCCESS);
        vkCmdResetQueryPool(cmd, pool, 0, samples + 1);
        for (unsigned i = 0; i < warmup; ++i) record(cmd);
        for (unsigned i = 0; i <= samples; ++i) {
            vkCmdWriteTimestamp(cmd, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, pool, i);
            if (i < samples) record(cmd);
        }
        CHECK(vkEndCommandBuffer(cmd) == VK_SUCCESS);
        commands.submit();
        std::array<std::uint64_t, samples + 1> times{};
        CHECK(vkGetQueryPoolResults(device, pool, 0, samples + 1, sizeof(times), times.data(),
                                    sizeof(times[0]), VK_QUERY_RESULT_64_BIT) == VK_SUCCESS);
        std::array<double, samples> us{};
        for (unsigned i = 0; i < samples; ++i)
            us[i] = vulkan::GpuTimer::ticks(times[i], times[i+1], gpu.timestampBits)
                    * properties.limits.timestampPeriod * .001;
        double total{};
        for (double sample : us) total += sample;
        std::ranges::sort(us);
        std::printf("%s samples=%u gpu_mean_us=%.2f gpu_p50_us=%.2f gpu_p95_us=%.2f\n", label, samples,
                    total / samples, us[samples / 2], us[samples * 95 / 100]);
        vkDestroyQueryPool(device, pool, nullptr);
    };
    VkPhysicalDeviceMemoryProperties memory{};
    vkGetPhysicalDeviceMemoryProperties(gpu.physical, &memory);
    VkDescriptorPool pool{};
    const VkDescriptorPoolSize resources[]{{VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 11},
        {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 2}, {VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 2}};
    const VkDescriptorPoolCreateInfo create{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO, nullptr, 0, 4, 3, resources};
    CHECK(vkCreateDescriptorPool(device, &create, nullptr, &pool) == VK_SUCCESS);
    auto output = [&](VkDeviceSize bytes, auto run) {
        VkBuffer buffer{};
        VkDeviceMemory allocation{};
        MUST(createBuffer(device, memory, bytes, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_VERTEX_BUFFER_BIT,
                          VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, buffer, allocation));
        run(buffer, bytes);
        vkDestroyBuffer(device, buffer, nullptr);
        vkFreeMemory(device, allocation, nullptr);
    };
    {
        constexpr VkExtent2D view{1920, 1080};
        constexpr unsigned count = 256;
        constexpr vulkan::LightTiles grid(view.width, view.height, count);
        vulkan::ForwardPlus pass(device, gpu.pipelineCache.get());
        MUST(pass.init(properties.limits, view, count));
        std::array<vulkan::ForwardPlus::Sphere, count> lights;
        std::minstd_rand gen(7787);
        for (auto& light : lights) {
            const float z = gen() % 80 + 8;
            light = {(int(gen() % 288) - 144) * z / 80, (int(gen() % 180) - 90) * z / 80, z, 4};
        }
        lights[0] = vulkan::ForwardPlus::Sphere::directional();
        std::array<vulkan::ForwardPlus::Depth, grid.count()> depths;
        depths.fill({5, 60});
        vulkan::MappedBuffer input(device), intervals(device);
        MUST(input.reserve(memory, sizeof(lights), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT));
        MUST(intervals.reserve(memory, sizeof(depths), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT));
        std::memcpy(input.data(), lights.data(), sizeof(lights));
        std::memcpy(intervals.data(), depths.data(), sizeof(depths));
        output(grid.maskBytes(), [&](VkBuffer masks, VkDeviceSize bytes) {
            vulkan::ForwardPlus::Bindings slot;
            MUST(pass.bind(slot, pool, {input.buffer(), sizeof(lights)}, {masks, bytes},
                           {intervals.buffer(), sizeof(depths)}));
            measure("forward_plus lights=256 extent=1920x1080", [&](auto cmd) { MUST(pass.record(cmd, slot, count, 1)); });
        });
    }
    {
        constexpr unsigned count = 65536;
        vulkan::GpuParticles pass(gpu.physical, device, gpu.pipelineCache.get());
        MUST(pass.init(count));
        vulkan::GpuParticles::Slot slot(device);
        const ParticleEmitter emitter{.rate=0, .burst=count};
        output(sizeof(SpriteInstance) * count, [&](VkBuffer sprites, VkDeviceSize bytes) {
            MUST(pass.bind(slot, pool, sprites, bytes));
            measure("particle_sim instances=65536", [&](auto cmd) { MUST(pass.simulate(cmd, slot, emitter, .5, 256, 360)); });
        });
    }
    {
        constexpr VkExtent2D view{1920, 1080};
        constexpr VkDeviceSize bytes = view.width * view.height * sizeof(vulkan::TemporalResolve::Motion);
        vulkan::TemporalResolve taa(device, gpu.pipelineCache.get());
        MUST(taa.init(gpu.physical, view));
        VkBuffer motion{};
        VkDeviceMemory allocation{};
        MUST(createBuffer(device, memory, bytes, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                          VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, motion, allocation));
        Attachment current, resolved;
        MUST(current.create(gpu, view, color, samples, VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT,
                            VK_IMAGE_ASPECT_COLOR_BIT));
        MUST(resolved.create(gpu, view, color, samples, VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_STORAGE_BIT,
                             VK_IMAGE_ASPECT_COLOR_BIT));
        // Stable LDR input with a one-pixel diagonal reprojection and unit
        // linear depth. This measures the full history accumulation branch.
        Commands prepare(gpu);
        const auto cmd = prepare.cmd;
        const VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
        CHECK(vkBeginCommandBuffer(cmd, &begin) == VK_SUCCESS);
        const VkImageSubresourceRange range{VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        const VkImageMemoryBarrier init{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER, nullptr, 0, VK_ACCESS_TRANSFER_WRITE_BIT,
            VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_QUEUE_FAMILY_IGNORED,
            VK_QUEUE_FAMILY_IGNORED, current.image, range};
        vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
                             0, 0, nullptr, 0, nullptr, 1, &init);
        const VkClearColorValue clear{{.4f, .2f, .8f, 1}};
        vkCmdClearColorImage(cmd, current.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &clear, 1, &range);
        vkCmdFillBuffer(cmd, motion, 0, bytes, std::bit_cast<std::uint32_t>(1.f));
        const VkMemoryBarrier visible{VK_STRUCTURE_TYPE_MEMORY_BARRIER, nullptr,
                                      VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT};
        const VkImageMemoryBarrier ready{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER, nullptr, VK_ACCESS_TRANSFER_WRITE_BIT,
            VK_ACCESS_SHADER_READ_BIT, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
            VK_QUEUE_FAMILY_IGNORED, VK_QUEUE_FAMILY_IGNORED, current.image, range};
        vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                             0, 1, &visible, 0, nullptr, 1, &ready);
        CHECK(vkEndCommandBuffer(cmd) == VK_SUCCESS);
        prepare.submit();
        VkSampler sampler{};
        const VkSamplerCreateInfo info{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
        CHECK(vkCreateSampler(device, &info, nullptr, &sampler) == VK_SUCCESS);
        vulkan::TemporalResolve::Bindings slot;
        MUST(taa.bind(slot, pool, sampler, current.view, motion, bytes, resolved.image, resolved.view));
        measure("temporal extent=1920x1080", [&](auto command) { MUST(taa.record(command, slot)); });
        vkDestroySampler(device, sampler, nullptr);
        current.destroy(device);
        resolved.destroy(device);
        vkDestroyBuffer(device, motion, nullptr);
        vkFreeMemory(device, allocation, nullptr);
    }
    vkDestroyDescriptorPool(device, pool, nullptr);
}
