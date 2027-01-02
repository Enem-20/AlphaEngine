#pragma once

// The capture and submission helpers live in vulkan_stages.cpp / VulkanIndexed.hpp.
namespace streamed {
using E = TextureEncoding;
using namespace texture_levels;

inline Asset<Texture> asset(const Texture& texture, unsigned revision) {
    return MUST(Asset<Texture>::take({"Texture", sizeof(Texture), alignof(Texture), &texture, revision}));
}

inline void submit(const VulkanDevice& gpu, const TextureBatch& batch) {
    indexed::Commands commands(gpu);
    const VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO, nullptr, 0, nullptr};
    CHECK(vkBeginCommandBuffer(commands.cmd, &begin) == VK_SUCCESS);
    batch.upload(commands.cmd);
    CHECK(vkEndCommandBuffer(commands.cmd) == VK_SUCCESS);
    commands.submit();
}

inline void measure(const VulkanDevice& gpu, const Texture& texture, const char* name, float side) {
    Textures textures(gpu);
    MUST(textures.init());
    using Clock = std::chrono::steady_clock;
    using Micros = std::chrono::duration<double,std::micro>;
    std::array<double, 101> elapsed;
    std::array<Quad, 1> quads{};
    quads[0].xy = {0,0, side,0, side,side, 0,side};
    for (unsigned i = 0; i < elapsed.size()+5; ++i) {
        auto image = asset(texture, i+1);
        quads[0].texture = &image;
        auto start = Clock::now();
        auto batch = MUST(textures.prepare(quads, false));
        submit(gpu, *batch);
        auto finish = Clock::now();
        if (i >= 5) elapsed[i-5] = Micros(finish-start).count();
    }
    auto memory = textures.memory();
    auto stable = asset(texture, elapsed.size()+5);
    quads[0].texture = &stable;
    auto start = Clock::now();
    constexpr unsigned repeats = 10000;
    for (unsigned i = 0; i < repeats; ++i) CHECK(!MUST(textures.prepare(quads, false))->hasTransfers());
    const auto warm = Micros(Clock::now()-start).count()/repeats;
    std::ranges::sort(elapsed);
    std::printf("texture=%s side_px=%u transfer_bytes=%llu resident_bytes=%llu upload_p50_us=%.2f "
                "upload_p95_us=%.2f cached_prepare_us=%.3f\n", name, unsigned(side),
                static_cast<unsigned long long>(texture.mips ? memory.streamedUploads : texture.pixels.size()),
                static_cast<unsigned long long>(memory.textures), elapsed[50], elapsed[95], warm);
}

inline int benchmark() {
    VkInstance instance{};
    VkInstanceCreateInfo create{};
    create.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
    CHECK(vkCreateInstance(&create, nullptr, &instance) == VK_SUCCESS);
    {
        VulkanDevice gpu;
        open(instance, gpu);
        VkPhysicalDeviceProperties properties{};
        vkGetPhysicalDeviceProperties(gpu.physical, &properties);
        std::printf("device=%s texture_bc=%u\n", properties.deviceName, unsigned(gpu.textureBC));
        constexpr unsigned n = levels(1024,1024);
        std::vector<std::uint8_t> pixels(offset(E::Rgba8,1024,1024,n), 255);
        std::vector<std::uint8_t> blocks(offset(E::Bc1,1024,1024,n));
        for (unsigned i = 0; i < blocks.size(); i += 8) blocks[i] = blocks[i+1] = 255;
        const auto base = std::span(pixels).first(1024*1024*4);
        const TextureMipData rgba{E::Rgba8, pixels, n}, compressed{E::Bc1, blocks, n};
        measure(gpu, {1024,1024,base}, "legacy_rgba", 128);
        measure(gpu, {1024,1024,base,&rgba}, "mips_rgba", 128);
        measure(gpu, {1024,1024,base,&compressed}, "mips_bc1", 128);
        measure(gpu, {1024,1024,base,&compressed}, "mips_bc1", 1024);
    }
    vkDestroyInstance(instance, nullptr);
    return 0;
}

inline void exercise(VulkanDevice& gpu) {
    const auto originalBudget = gpu.textureBudgetMiB;
    gpu.textureBudgetMiB = 1;
    Textures textures(gpu);
    MUST(textures.init());
    gpu.textureBudgetMiB = originalBudget;
    CHECK(textures.memory().streamingBudget == 1u << 20);

    constexpr auto n = levels(1024, 1024);
    std::vector<std::uint8_t> pixels(offset(E::Rgba8, 1024, 1024, n), 255);
    const TextureMipData chain{E::Rgba8, pixels, n};
    const Texture texture{1024, 1024, std::span(pixels).first(1024*1024*4), &chain};
    auto a = asset(texture, 101), b = asset(texture, 102), c = asset(texture, 103);
    auto make = [](const auto& image, float side) {
        Quad q{};
        q.texture = &image;
        q.xy = {0,0, side,0, side,side, 0,side};
        q.color = {1,1,1,1};
        return q;
    };
    auto prepare = [&](const auto& quads, float zoom = 1.f) {
        auto batch = MUST(textures.prepare(quads, false, {1080, zoom}));
        if (batch->hasTransfers()) submit(gpu, *batch);
        return batch;
    };
    auto small = std::array{make(a, 32), make(a, 64)};
    auto first = prepare(small);
    CHECK(first->hasTransfers() && first->images().size() == 1);
    auto stats = textures.memory();
    CHECK(stats.streamedUploads == offset(E::Rgba8, 64, 64, 7));
    CHECK(stats.reducedTextures == 1 && stats.streamedTextures == stats.streamedUploads);
    CHECK(!prepare(small)->hasTransfers());
    CHECK(textures.memory().streamedUploads == 0);
    auto second = prepare(small, 2);
    CHECK(second->hasTransfers() && first->images()[0] != second->images()[0]);
    CHECK(textures.memory().streamedTextures == offset(E::Rgba8, 128, 128, 8));
    CHECK(!prepare(small, 1.8f)->hasTransfers());
    auto full = std::array{make(a, 1024), make(b, 1024), make(c, 1024)};
    CHECK(prepare(full)->hasTransfers());
    stats = textures.memory();
    CHECK(stats.streamedTextures <= stats.streamingBudget && stats.reducedTextures == 3);
    std::ranges::reverse(full);
    CHECK(!prepare(full)->hasTransfers());
    CHECK(!textures.memory().streamedUploads);
    MUST(textures.prepare({}));
    CHECK(!textures.memory().streamedTextures && !textures.memory().cachedTextures);

    // Three full chains fit in 16 MiB but not in one 8 MiB burst. Every
    // texture must become resident, even if its preview already exists.
    {
        gpu.textureBudgetMiB = 16;
        Textures progressive(gpu);
        MUST(progressive.init());
        gpu.textureBudgetMiB = originalBudget;
        for (unsigned frame = 0; frame < 3; ++frame) {
            const auto batch = MUST(progressive.prepare(full, false));
            CHECK(batch->hasTransfers());
            submit(gpu, *batch);
            auto now = progressive.memory();
            CHECK(now.streamedUploads <= 8u << 20 && now.reducedTextures == 2-frame);
            CHECK(now.streamedTextures + now.cachedTextures <= now.streamingBudget);
        }
        CHECK(!MUST(progressive.prepare(full, false))->hasTransfers());
        CHECK(progressive.memory().streamedTextures == pixels.size()*3);
    }

    // Each codec uses a white block. Sample the chain on the GPU, and then
    // force the software path even on devices that support every codec.
    unsigned revision = 103;
    const bool bc = gpu.textureBC, etc = gpu.textureETC2;
    for (bool forceFallback : {false, true}) {
        gpu.textureBC = bc && !forceFallback;
        gpu.textureETC2 = etc && !forceFallback;
        Textures compressed(gpu);
        MUST(compressed.init());
        for (auto mode : {E::Bc1, E::Bc3, E::Etc2}) {
            constexpr unsigned side = 63, count = levels(side,side);
            std::vector<std::uint8_t> blocks(offset(mode,side,side,count));
            for (unsigned i = 0; i + blockSize(mode) <= blocks.size(); i += blockSize(mode)) {
                const unsigned p = mode == E::Bc3 ? i+8 : i;
                if (mode == E::Bc3) blocks[i] = 255;
                blocks.at(p) = blocks.at(p+1) = 255;
                if (mode == E::Etc2) blocks[p+2] = 255;
            }
            const TextureMipData packed{mode, blocks, count};
            const Texture tex{side,side,std::span(pixels).first(side*side*4),&packed};
            auto image = asset(tex, ++revision);
            auto batch = drawFrame(gpu, compressed, "vk-vulkan_vertex", -.1f, &image);
            CHECK(batch->hasTransfers());
            const auto bytes = compressed.memory().streamedUploads;
            const bool native = mode == E::Etc2 ? gpu.textureETC2 : gpu.textureBC;
            CHECK(bytes == (native ? blocks.size() : offset(E::Rgba8,side,side,count)));
        }
    }
    gpu.textureBC = bc;
    gpu.textureETC2 = etc;
    const TextureMipData bad{E::Rgba8, pixels, n-1};
    const Texture malformed{1024,1024,texture.pixels,&bad};
    const auto invalid = asset(malformed, ++revision);
    CHECK_ERROR(textures.prepare(std::array{make(invalid, 64)}));
}
}
