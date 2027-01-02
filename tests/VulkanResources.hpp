#pragma once

namespace resources {
void ranges() {
    vulkan::DeviceRanges free(1024);
    CHECK(free.acquire(0, 1) == VK_WHOLE_SIZE && free.acquire(4, 3) == VK_WHOLE_SIZE);
    CHECK(free.acquire(13, 1) == 0 && free.acquire(512, 256) == 256);
    CHECK(free.acquire(UINT64_MAX, 16) == VK_WHOLE_SIZE);
    CHECK(free.space().available == 499 && free.space().largest == 256);
    CHECK(free.acquire(256, 256) == 768);
    CHECK(free.acquire(240, 16) == 16);
    free.release(0, 13);
    free.release(16, 240);
    free.release(768, 256);
    free.release(256, 512);
    CHECK(free.space().largest == 1024 && free.acquire(1024, 1) == 0);
    CHECK(free.acquire(1, 1) == VK_WHOLE_SIZE);
}

template<std::size_t bytesPerItem>
void instances() {
    using Value = std::array<float, bytesPerItem / sizeof(float)>;
    std::array<Value, 512> items{};
    std::array<std::uint32_t, 512> indices{};
    std::array<std::byte, sizeof(items) + sizeof(indices)> dest;
    vulkan::InstanceUpload upload;
    const auto update = [&] {
        upload.update<Value>(dest.data(), items.size(), indices, [&](auto i) { return items[i]; });
        CHECK(!std::memcmp(items.data(), dest.data(), sizeof(items)));
        CHECK(!std::memcmp(indices.data(), dest.data() + sizeof(items), sizeof(indices)));
        return upload.written();
    };
    CHECK(update() == dest.size());
    CHECK(update() == 0);
    items.back().back() = -0.f;
    CHECK(update() == sizeof(Value));
    indices[11] = 123;
    CHECK(update() == sizeof(indices));
    CHECK(update() == 0);
    upload.invalidate();
    dest.fill(std::byte{0xff});
    CHECK(update() == dest.size());
    for (auto& item : items) item[2] = 1;
    CHECK(update() == sizeof(items));
    for (unsigned i = 0; i < 32; ++i) { items[0][1] = float(i); update(); }
    CHECK(update() == 0);
}

void pool(const VulkanDevice& gpu) {
    VkPhysicalDeviceMemoryProperties memory{};
    vkGetPhysicalDeviceMemoryProperties(gpu.physical, &memory);
    vulkan::DevicePool pool;
    vulkan::DeviceAllocation empty;
    CHECK(!pool.allocate(gpu.device, memory, {4096, 256, 0}, empty));
    {
        vulkan::DeviceAllocation first, last, reused;
        VkMemoryRequirements req{4096, 256, UINT32_MAX};
        MUST(pool.allocate(gpu.device, memory, req, first));
        {
            vulkan::DeviceAllocation middle;
            MUST(pool.allocate(gpu.device, memory, req, middle));
            MUST(pool.allocate(gpu.device, memory, req, last));
            CHECK(middle.offset() == 4096 && last.offset() == 8192);
            CHECK(first.memory() == last.memory() && pool.stats().blocks == 1);
        }
        CHECK(pool.stats().fragmented == 4096);
        MUST(pool.allocate(gpu.device, memory, req, reused));
        CHECK(reused.offset() == 4096 && pool.stats().fragmented == 0);
        CHECK(!pool.allocate(gpu.device, memory, req, first));
    }
    CHECK(pool.stats().reserved == 0);
}

void cache(VulkanDevice& gpu) {
    namespace fs = std::filesystem;
    const auto root = fs::temp_directory_path() /
        ("alpha-vk-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    CHECK(fs::create_directory(root));
    VkPhysicalDeviceProperties props{};
    vkGetPhysicalDeviceProperties(gpu.physical, &props);
    auto& state = gpu.pipelineCache;
    state.open(gpu.device, props, root);
    CHECK(state.get() && !state.restored());
    shadowTiles(gpu);
    state.close();
    // Some drivers return just a Vulkan header even after pipeline creation.
    if (!fs::is_empty(root)) {
        const auto file = fs::directory_iterator(root)->path();
        CHECK(file.extension() == ".vkcache");
        state.open(gpu.device, props, root);
        CHECK(state.get() && state.restored());
        state.close();
        // A valid Vulkan header with a corrupt payload must never reach the driver.
        std::vector<char> contents(fs::file_size(file));
        CHECK(Alpha::IO::InputFile(file, Alpha::IO::binary).read(contents.data(), contents.size()));
        contents.back() ^= 1;
        CHECK(Alpha::IO::OutputFile(file, Alpha::IO::binary).write(contents.data(), contents.size()));
        state.open(gpu.device, props, root);
        CHECK(state.get() && !state.restored());
        state.close();
        contents.back() ^= 1;
        CHECK(Alpha::IO::OutputFile(file, Alpha::IO::binary).write(contents.data(), contents.size()));
        ++props.driverVersion;
        state.open(gpu.device, props, root);
        CHECK(state.get() && !state.restored());
        state.close();
        --props.driverVersion;
        fs::resize_file(file, 11);
        state.open(gpu.device, props, root);
        CHECK(state.get() && !state.restored());
        state.close();
    }
    fs::remove_all(root);
    state.open(gpu.device, props, {});
    CHECK(state.get() && !state.restored());
}
}
