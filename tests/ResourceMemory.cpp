#include "Check.hpp"
#include <Alpha/Engine/Runtime.hpp>
#include <ResourceManager.hpp>
#include <ResourceMemory.hpp>

#include <array>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <span>

using namespace Alpha::Engine;

namespace {
const std::filesystem::path root = "resource-memory-data";
constexpr std::uint8_t bmp[]{
    'B','M',58,0,0,0, 0,0,0,0, 54,0,0,0,
    40,0,0,0, 1,0,0,0, 1,0,0,0, 1,0,24,0,
    0,0,0,0, 4,0,0,0, 0,0,0,0, 0,0,0,0, 0,0,0,0, 0,0,0,0,
    0,0,255,0
};
constexpr std::uint8_t wav[]{
    'R','I','F','F',38,0,0,0, 'W','A','V','E',
    'f','m','t',' ',16,0,0,0, 1,0,1,0, 0x80,0xbb,0,0, 0x80,0xbb,0,0, 1,0,8,0,
    'd','a','t','a',2,0,0,0, 0,128
};

bool contains(std::span<const std::byte> storage, const void* ptr, std::size_t size) {
    const auto offset = reinterpret_cast<std::uintptr_t>(ptr) - reinterpret_cast<std::uintptr_t>(storage.data());
    return size <= storage.size() && offset <= storage.size() - size;
}

void registry() {
    struct alignas(64) Item {
        int& destroyed;
        explicit Item(int& count) : destroyed(count) {}
        Item(const Item&) = delete;
        ~Item() { ++destroyed; }
    };
    std::array<std::byte, 1024> bytes;
    auto memory = ResourceMemory::fixed(bytes);
    int destroyed = 0;
    std::shared_ptr<Item> pinned;
    {
        ResourceManager manager(memory);
        pinned = MUST(manager.create<Item>("item", destroyed));
        CHECK(contains(bytes, pinned.get(), sizeof(Item)));
        CHECK(reinterpret_cast<std::uintptr_t>(pinned.get()) % alignof(Item) == 0);
        MUST(manager.addResource("value", 42));
        CHECK(contains(bytes, MUST(manager.getResource<int>("value")).get(), sizeof(int)));
        CHECK_ERROR(manager.addResource("value", 100));
        CHECK(manager.memory().stats().used == sizeof(Item) + sizeof(int));
        CHECK_ERROR(manager.create<std::array<std::byte, 2048>>("overflow"));
        CHECK(memory.stats().failures == 1);
        auto file = MUST(manager.readFile(root / "red.bmp"));
        CHECK(contains(bytes, file->bytes.data(), sizeof(bmp)));
        CHECK(file->bytes.size() == sizeof(bmp) && MUST(manager.cachedFile(root / "red.bmp")) == file);
        MUST(manager.invalidateFile(root / "red.bmp"));
        CHECK_ERROR(manager.cachedFile(root / "red.bmp"));
        manager.unloadResources();
        CHECK(file->bytes[0] == 'B' && memory.stats().used == sizeof(Item) + sizeof(bmp));
    }
    CHECK(!destroyed && memory.stats().used == sizeof(Item));
    std::weak_ptr<Item> weak = pinned;
    pinned.reset();
    CHECK(weak.expired() && destroyed == 1 && memory.stats().allocations == 0);

    auto snapshot = ResourceManager(MUST(ResourceMemory::pool(1024))).readFile(root / "red.bmp");
    CHECK(snapshot && (*snapshot)->bytes[56] == static_cast<char>(0xff));
}

void replacement() {
    std::array<std::byte, 16> bytes;
    ResourceManager manager(ResourceMemory::fixed(bytes));
    const auto path = root / "content.bin";
    MUST(writeDocumentFile(path, "first"));
    const auto first = MUST(manager.readFile(path))->version;
    MUST(writeDocumentFile(path, "second version"));
    auto pinned = MUST(manager.readFile(path));
    CHECK(first != pinned->version && pinned->bytes == "second version");
    MUST(writeDocumentFile(path, "third"));
    auto blocked = manager.readFile(path);
    CHECK(!blocked && blocked.error().starts_with("Resource memory"));
    CHECK(pinned->bytes == "second version");
    pinned.reset();
    CHECK(MUST(manager.readFile(path))->bytes == "third");
    MUST(writeDocumentFile(path, {}));
    CHECK(MUST(manager.readFile(path))->bytes.empty());
    CHECK(manager.memory().stats().used == 0);
}

void retry(char** argv) {
    auto memory = ResourceMemory::dynamic(sizeof(bmp) + 4);
    auto runtime = MUST(Runtime::create({.workers = 2, .assetRoot = root, .headless = true,
                                         .resourceMemory = memory}));
    MUST(runtime.loadModule(argv[1]));
    MUST(runtime.loadModule(argv[2]));
    auto load = [&] { return runtime.resources().load<Texture>("red.bmp"); };
    auto blocked = MUST(runtime.resources().memory().allocate(4));
    auto extra = MUST(memory.allocate(1));
    auto raw = load();
    CHECK(!raw && raw.error().contains("Resource memory"));
    CHECK(memory.stats().failures == 1 && memory.stats().used == 5);
    extra.reset();
    auto failed = load();
    CHECK(!failed && failed.error().contains("Resource memory") && memory.stats().failures == 2);
    blocked.reset();
    CHECK(MUST(load())->pixels[0] == 255);
    CHECK(memory.stats().used == sizeof(bmp) + 4 && memory.stats().peak == memory.stats().capacity);

    const auto first = MUST(load()).version();
    std::error_code ec;
    const auto file = root / "red.bmp";
    const auto stamp = std::filesystem::last_write_time(file, ec);
    CHECK(!ec);
    std::filesystem::last_write_time(file, stamp + std::chrono::seconds(2), ec);
    CHECK(!ec && MUST(load()).version() != first && memory.stats().failures == 2);
    MUST(runtime.resources().unload("red.bmp"));
    CHECK(memory.stats().used == 0);
}

void modules(char** argv) {
    static std::array<std::byte, 4096> bytes;
    auto memory = ResourceMemory::fixed(bytes);
    Asset<Texture> pinned;
    {
        auto runtime = MUST(Runtime::create({.workers = 4, .assetRoot = root, .headless = true,
                                             .resourceMemory = memory}));
        for (int i = 1; i <= 4; ++i) MUST(runtime.loadModule(argv[i]));
        const auto resources = runtime.resources();
        MUST(resources.save("number.asav", 42));
        {
            const auto number = MUST(resources.loadSharedAsync<int>("number.asav").get());
            CHECK(contains(bytes, number.get(), sizeof(int)) && *number == 42);
            MUST(resources.unload("number.asav"));
            CHECK(memory.stats().used == sizeof(int));
        }
        MUST(runtime.jobs().parallelFor(32, [&](std::size_t) {
            auto image = MUST(resources.load<Texture>("red.bmp"));
            CHECK(contains(bytes, image->pixels.data(), image->pixels.size_bytes()));
        }, 1));
        pinned = MUST(resources.load<Texture>("red.bmp"));
        CHECK(memory.stats().used == sizeof(bmp) + 4 && memory.stats().allocations == 2);
        MUST(runtime.loadModule(argv[1]));
        CHECK(memory.stats().used == 4);
        auto next = MUST(resources.load<Texture>("red.bmp"));
        CHECK(next.get() != pinned.get() && memory.stats().used == sizeof(bmp) + 8);
        auto audio = MUST(resources.loadAsync<AudioClip>("tone.wav").get());
        auto model = MUST(resources.load<Model>("triangle.obj"));
        CHECK(audio->frames() == 2 && audio->samples.front() == -1.f);
        CHECK(contains(bytes, audio->samples.data(), audio->samples.size_bytes()));
        CHECK(model->vertices.size() == 3 && model->indices.size() == 3);
        CHECK(contains(bytes, model->vertices.data(), model->vertices.size_bytes()));
        CHECK(contains(bytes, model->indices.data(), model->indices.size_bytes()));
        MUST(runtime.unloadModule("AlphaTexture"));
    }
    CHECK(memory.stats().used == 4 && pinned->pixels[0] == 255);
    pinned = {};
    CHECK(memory.stats().allocations == 0);
}
}

int main(int argc, char** argv) {
    CHECK(argc == 5);
    MUST(writeDocumentFile(root / "red.bmp", {reinterpret_cast<const char*>(bmp), sizeof(bmp)}));
    MUST(writeDocumentFile(root / "tone.wav", {reinterpret_cast<const char*>(wav), sizeof(wav)}));
    MUST(writeDocumentFile(root / "triangle.obj", "v 0 0 0\nv 1 0 0\nv 0 1 0\nf 1 2 3\n"));
    registry();
    replacement();
    retry(argv);
    modules(argv);
}
