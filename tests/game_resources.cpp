#include "Check.hpp"
#include <Alpha/Engine/GameResources.hpp>
#include <Alpha/Engine/GameMaterial.hpp>
#include <cstdint>
#include <filesystem>

using namespace Alpha::Engine;

namespace {
struct alignas(128) Texture {
    inline static int live{}, reads{};
    Texture() noexcept { ++live; }
    Texture(const Texture&) = delete;
    ~Texture() { --live; }
    Status load(GameAssets&, const char* name) {
        ++reads;
        if (std::strcmp(name, "art/texture")) return fail("Missing texture");
        return {};
    }
};

void cache(auto& resources) {
    Texture::reads = 0;
    GameAssets assets;
    CHECK_ERROR(resources.template load<GameMaterial<512, 6>>(assets, "missing"));
    CHECK_ERROR(resources.template load<Texture>(assets, nullptr));
    CHECK_ERROR(resources.template load<Texture>(assets, ""));
    CHECK_ERROR(resources.template load<Texture>(assets, "broken"));
    CHECK(!resources.size() && !resources.usedBytes() && !Texture::live && Texture::reads == 1);
    const auto path = std::filesystem::path("art/../art/texture");
    auto* first = MUST(resources.template load<Texture>(assets, path));
    CHECK(Texture::reads == 2 && Texture::live == 1 && resources.size() == 1);
    CHECK(reinterpret_cast<std::uintptr_t>(first) % alignof(Texture) == 0);
    CHECK(MUST(resources.template load<Texture>(assets, "art/texture")) == first);
    CHECK(MUST(resources.template load<Texture>("art/texture")) == first);
    CHECK_ERROR(resources.template load<GameMaterial<512, 6>>(assets, "art/texture"));
    CHECK(Texture::reads == 2);
    auto handle = MUST(resources.template handle<Texture>("art/texture"));
    MUST(resources.remove("art/texture"));
    CHECK(!resources.get(handle) && !Texture::live);
    MUST(resources.template load<Texture>(assets, "art/texture"));
    CHECK(Texture::reads == 3 && !resources.get(handle));
    resources.clear();
    CHECK(!Texture::live);
}

void growth() {
    GameResources<1, 1, 2> resources, other;
    unsigned char data[128]{};
    auto first = MUST(resources.add("asset5458664af9f", 42));
    int* address = resources.get(first);
    auto second = MUST(resources.add("asset526efca37ae", 50));
    CHECK(!other.get(first) && !resources.get(FixedHandle<int>{}));
    CHECK_ERROR(resources.add("asset5458664af9f", 0));
    CHECK_ERROR(resources.load<float>("asset526efca37ae"));
    const auto bytes = MUST(resources.save<int>("asset5458664af9f", data, sizeof(data)));
    const std::string prefix(140, 'x');
    for (int i = 0; i < 5000; ++i)
        MUST(resources.add((prefix + std::to_string(i)).c_str(), i));
    CHECK(resources.size() == 5002 && resources.usedBytes() == 5002 * sizeof(int));
    CHECK(resources.get(first) == address && *address == 42 && *resources.get(second) == 50);
    for (int i = 0; i < 5000; ++i) {
        const auto name = prefix + std::to_string(i);
        CHECK(*MUST(resources.load<int>(name.c_str())) == i);
        if (i % 2) MUST(resources.remove(name.c_str()));
    }
    CHECK_ERROR(resources.restore<int>("copy", data, bytes - 1));
    CHECK(resources.size() == 2502);
    CHECK(MUST(resources.restore<int>("asset526efca37ae", data, bytes)) == second);
    CHECK(*resources.get(second) == 42);
    MUST(resources.remove("asset5458664af9f"));
    const auto replacement = MUST(resources.restore<int>("copy", data, bytes));
    CHECK(!resources.get(first) && *resources.get(replacement) == 42);
    resources.clear();
    CHECK(!resources.get(replacement) && !resources.size() && !resources.usedBytes());
    MUST(resources.add("asset5458664af9f", 1));
    CHECK(!resources.get(first));
}
}

int main() {
    GameResources<> dynamic;
    FixedResources<2, 2048> fixed;
    cache(dynamic);
    cache(fixed);
    growth();
}
