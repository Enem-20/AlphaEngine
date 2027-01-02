#pragma once

// Render a sprite moving from (32,32) to (40,48). Its edge exposes a black
// neighbour, allowing history to blend. Flat interiors clamp to current RGB.
struct TemporalFrame {
    vulkan::TemporalResolve& pass;
    vulkan::TemporalResolve::Bindings bindings;
    Attachment output;
};

void checkTemporalResolve(const VulkanDevice& gpu, VkImageView current, auto& render) {
    using Resolve = vulkan::TemporalResolve;
    Resolve resolve(gpu.device, gpu.pipelineCache.get());
    CHECK_ERROR(resolve.init(gpu.physical, {}));
    MUST(resolve.init(gpu.physical, size));
    TemporalFrame frame{resolve};
    VkPhysicalDeviceMemoryProperties memory{};
    vkGetPhysicalDeviceMemoryProperties(gpu.physical, &memory);
    vulkan::MappedBuffer motion(gpu.device);
    std::vector<Resolve::Motion> pixels(size.width * size.height);
    MUST(motion.reserve(memory, pixels.size() * sizeof(pixels[0]), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT));
    MUST(frame.output.create(gpu, size, color, samples, VK_IMAGE_USAGE_STORAGE_BIT |
                             VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT, VK_IMAGE_ASPECT_COLOR_BIT));
    VkSampler sampler{};
    const VkSamplerCreateInfo sample{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
    CHECK(vkCreateSampler(gpu.device, &sample, nullptr, &sampler) == VK_SUCCESS);
    VkDescriptorPool pool{};
    const VkDescriptorPoolSize resources[]{{VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 6},
        {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 2}, {VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 2}};
    const VkDescriptorPoolCreateInfo request{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO, nullptr, 0, 2, 3, resources};
    CHECK(vkCreateDescriptorPool(gpu.device, &request, nullptr, &pool) == VK_SUCCESS);
    MUST(resolve.bind(frame.bindings, pool, sampler, current, motion.buffer(), motion.capacity(),
                      frame.output.image, frame.output.view));
    auto sampleFrame = [&](double t, Resolve::Motion delta) {
        std::ranges::fill(pixels, delta);
        std::memcpy(motion.data(), pixels.data(), motion.capacity());
        return render(t, 1, 1, &frame);
    };
    constexpr auto edge = (48 * size.width + 36) * 4 + 2;
    constexpr auto center = (48 * size.width + 40) * 4 + 2;
    constexpr Resolve::Motion still{0, 0, 10, 10}, moving{-8, -16, 10, 10};
    sampleFrame(0, still);
    const auto blended = sampleFrame(.5, moving);
    CHECK(std::abs(int(blended[edge]) - 64) <= 1 && std::abs(int(blended[center]) - 128) <= 1);
    const auto accumulated = sampleFrame(.5, still);
    CHECK(std::abs(int(accumulated[edge]) - 96) <= 1);
    resolve.reset();
    const auto fresh = sampleFrame(.5, moving);
    CHECK(std::abs(int(fresh[edge]) - 128) <= 1);
    for (Resolve::Motion invalid : {Resolve::Motion{-8, -16, 10, 5}, Resolve::Motion{-200, -16, 10, 10}}) {
        sampleFrame(0, still);
        CHECK(sampleFrame(.5, invalid) == fresh);
    }
    vkDestroyDescriptorPool(gpu.device, pool, nullptr);
    vkDestroySampler(gpu.device, sampler, nullptr);
    frame.output.destroy(gpu.device);
}
