// SPDX-License-Identifier: MIT
#include <ResourceManager.hpp>

#include <array>
#include <atomic>
#include <barrier>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <latch>
#include <thread>

struct TileCount { int count; };

template<> struct ResourceCodec<TileCount> {
    static ResourceStatus save(const TileCount& value, const std::filesystem::path& path) {
        std::ofstream output(path);
        output << value.count;
        output.close();
        if (!output) return std::unexpected("Cannot write tile count");
        return {};
    }
    static ResourceResult<TileCount> load(const std::filesystem::path& path) {
        std::ifstream input(path);
        TileCount value{};
        if (!(input >> value.count)) return std::unexpected("Cannot read tile count");
        return value;
    }
};

struct PinnedCounter {
    TileCount& value;
    PinnedCounter* self = this;
    std::mutex mutex{};
};

template<> struct ResourceCodec<PinnedCounter> {
    static ResourceStatus save(const PinnedCounter& root, const std::filesystem::path& path) {
        return ResourceCodec<TileCount>::save(root.value, path);
    }
    static ResourceResult<std::shared_ptr<PinnedCounter>> loadShared(const std::filesystem::path& path) {
        if (path.empty()) return std::shared_ptr<PinnedCounter>{};
        auto value = ResourceCodec<TileCount>::load(path);
        if (!value) return std::unexpected(std::move(value).error());
        struct Storage {
            TileCount value;
            PinnedCounter root{value};
        };
        auto owner = std::make_shared<Storage>();
        owner->value = *value;
        return std::shared_ptr<PinnedCounter>(owner, &owner->root);
    }
};

struct Link {
    int count;
    const Link* self = this;
};

template<> struct ResourceCodec<Link> {
    static ResourceResult<std::shared_ptr<Link>> snapshot(const Link& source) {
        if (source.self != &source) return std::unexpected("Invalid self link");
        return std::make_shared<Link>(source.count);
    }
    static ResourceStatus save(const Link& source, const std::filesystem::path& path) {
        if (source.self != &source) return std::unexpected("Broken self link");
        return ResourceCodec<TileCount>::save(TileCount{source.count}, path);
    }
};

struct MoveOnlyLink { std::unique_ptr<int> count; };

template<> struct ResourceCodec<MoveOnlyLink> {
    static ResourceResult<std::shared_ptr<MoveOnlyLink>> snapshot(const MoveOnlyLink& source) {
        if (!source.count) return std::shared_ptr<MoveOnlyLink>{};
        return std::make_shared<MoveOnlyLink>(std::make_unique<int>(*source.count));
    }
};

namespace {
namespace fs = std::filesystem;

#define CHECK(expr) do { if (!(expr)) { \
    std::fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #expr); \
    std::abort(); \
} } while (false)

template<class T>
T take(ResourceResult<T> result) {
    if (!result) {
        std::fprintf(stderr, "%s\n", result.error().c_str());
        std::abort();
    }
    return *std::move(result);
}

struct Asset {
    ResourceIdentity identity;
};

template<class T> concept DirectInput = requires(ResourceManager& manager, T&& value) {
    manager.addResource("test", std::forward<T>(value));
};
static_assert(!DirectInput<TileCount*>);
static_assert(!DirectInput<std::reference_wrapper<TileCount>>);
static_assert(!DirectInput<std::unique_ptr<TileCount>&>);
static_assert(!DirectInput<std::unique_ptr<TileCount[]>>);
static_assert(!DirectInput<std::nullptr_t>);

template<class T> concept SnapshotInput = requires(ResourceManager& manager, T&& value) {
    manager.addSnapshot("test", std::forward<T>(value));
};
static_assert(SnapshotInput<TileCount*> && SnapshotInput<const TileCount*>);
static_assert(!SnapshotInput<const char(&)[6]> && !SnapshotInput<PinnedCounter*>);

void snapshots(const fs::path& file) {
    ResourceManager manager;
    Link source{31};
    CHECK(manager.addResource("copy", source, file));
    CHECK(manager.addResource("rvalue", Link{31}));
    CHECK(manager.addSnapshot("pointer", &source));
    CHECK(manager.addSnapshot("reference", std::cref(source)));
    source.count = -1;
    for (const char* key : {"copy", "rvalue", "pointer", "reference"}) {
        const auto value = take(manager.getResource<Link>(key));
        CHECK(value->self == value.get() && value->count == 31);
    }
    source.self = nullptr;
    auto invalid = manager.addResource("invalid", source);
    CHECK(!invalid && invalid.error() == "Invalid self link");
    CHECK(!manager.addSnapshot("invalid", std::ref(source)));
    CHECK(!manager.getResource<Link>("invalid"));

    MoveOnlyLink link{std::make_unique<int>(21)};
    CHECK(manager.addResource("move-only", link));
    CHECK(manager.addSnapshot("move-only-ref", std::ref(link)));
    link.count.reset();
    CHECK(*take(manager.getResource<MoveOnlyLink>("move-only"))->count == 21);
    CHECK(*take(manager.getResource<MoveOnlyLink>("move-only-ref"))->count == 21);
    CHECK(!manager.addResource("empty", link));
    CHECK(!manager.getResource<MoveOnlyLink>("empty"));

    auto owned = std::make_shared<Link>(4);
    CHECK(manager.addResource("retained", owned));
    CHECK(take(manager.getResource<Link>("retained")) == owned);
    CHECK(manager.saveAllResources());
    CHECK(take(manager.loadResource<TileCount>(file))->count == 31);
}

void ownership(const fs::path& file) {
    ResourceManager manager;
    {
        TileCount source{10};
        CHECK(manager.addResource("copied", source));
        CHECK(manager.addSnapshot("pointer", &source, file));
        CHECK(manager.addSnapshot("reference", std::ref(source)));
        CHECK(manager.addSnapshot("constant", std::cref(source)));
        CHECK(!manager.addSnapshot("null", static_cast<TileCount*>(nullptr)));
        CHECK(!manager.addResource("unowned", std::shared_ptr<TileCount>(std::shared_ptr<void>{}, &source)));
        source.count = -1;
    }
    for (const char* key : {"copied", "pointer", "reference", "constant"})
        CHECK(take(manager.getResource<TileCount>(key))->count == 10);
    CHECK(manager.saveAllResources());
    CHECK(take(manager.loadResource<TileCount>(file))->count == 10);
    manager.unloadResources();

    struct MoveOnly { std::unique_ptr<int> count; };
    CHECK(manager.addResource("moved", MoveOnly{std::make_unique<int>(11)}));
    CHECK(*take(manager.getResource<MoveOnly>("moved"))->count == 11);
    auto unique = std::make_unique<TileCount>(12);
    TileCount* original = unique.get();
    CHECK(manager.addResource("owned", std::move(unique), file));
    CHECK(!unique && take(manager.getResource<TileCount>("owned")).get() == original);
    CHECK(!manager.addResource("null", std::unique_ptr<TileCount>{}));
    std::weak_ptr<TileCount> weak = take(manager.getResource<TileCount>("owned"));
    CHECK(manager.addResource("promoted", weak));
    CHECK(manager.saveAllResources());
    CHECK(manager.removeResource<TileCount>("owned"));
    CHECK(weak.lock() == take(manager.getResource<TileCount>("promoted")));
    manager.unloadResources();
    CHECK(weak.expired() && !manager.addResource("expired", weak));

    CHECK(!manager.loadResource<PinnedCounter>({}));
    auto missing = manager.loadResource<PinnedCounter>(file / "absent");
    CHECK(!missing && missing.error() == "Cannot read tile count");
    auto pinned = take(manager.loadResource<PinnedCounter>(file));
    CHECK(pinned->self == pinned.get() && pinned->value.count == 12);
    CHECK(manager.addResource("root", pinned, file));
    pinned.reset();
    auto retained = take(manager.getResource<PinnedCounter>("root"));
    retained->value.count = 13;
    CHECK(manager.saveAllResources());
    manager.unloadResources();
    CHECK(retained->self == retained.get() && retained->value.count == 13);
    CHECK(take(manager.loadResource<TileCount>(file))->count == 13);
}

void plainObjects(const fs::path& file) {
    struct Noncopyable {
        std::mutex mutex;
        int value;
        explicit Noncopyable(int n) : value(n) {}
    };
    ResourceManager manager;
    auto plain = take(manager.create<Noncopyable>("one", 7));
    auto count = take(manager.create<TileCount>("one", 1));
    CHECK(!manager.create<TileCount>("", 2));
    CHECK(!manager.addResource("one", count));
    CHECK(!manager.addResource("two", std::shared_ptr<TileCount>{}));
    CHECK(!manager.setResourcePath<TileCount>("absent", file));
    CHECK(manager.setResourcePath<TileCount>("one", file));
    CHECK(manager.renameResource<TileCount>(hash_string("one"), "two"));
    CHECK(!manager.getResource<TileCount>("one"));
    CHECK(take(manager.getResource<TileCount>(std::string("two"))) == count);
    CHECK(take(manager.getResource<Noncopyable>("one")) == plain);
    CHECK(manager.addResource("occupied", std::make_shared<TileCount>(4)));
    CHECK(!manager.renameResource<TileCount>("two", "occupied"));
    CHECK(manager.renameResource<TileCount>("two", "two"));
    count->count = 3;
    CHECK(manager.saveAllResources());
    CHECK(take(manager.loadResource<TileCount>(file))->count == 3);
    CHECK(manager.removeResource<TileCount>(hash_string("two")));
    CHECK(!manager.removeResource<TileCount>("two"));
    CHECK(manager.removeResource<Noncopyable>("one"));
    CHECK(plain->value == 7);

    constexpr std::string_view first = "urpnPJHRfpnN8Pdp0A", second = "cpdLRfdp0TLRNRr0Tq";
    static_assert(first != second && hash_string(first) == hash_string(second));
    CHECK(manager.addResource(first, count));
    CHECK(!manager.create<TileCount>(second, 7));
    CHECK(!manager.getResource<TileCount>(second));
    CHECK(!manager.setResourcePath<TileCount>(second, file));
    CHECK(!manager.renameResource<TileCount>(second, "unused"));
    CHECK(!manager.renameResource<TileCount>(first, second));
    CHECK(!manager.removeResource<TileCount>(second));
    CHECK(take(manager.getResource<TileCount>(first)) == count);
}

struct Texture {
    ResourceIdentity identity;
    std::byte pixel_{};

    std::byte pixel() const { return pixel_; }
    void setPixel(std::byte value) { pixel_ = value; }

    std::vector<std::byte> serialize() const { return {pixel()}; }
    static ResourceResult<std::shared_ptr<Texture>> deserialize(const std::vector<std::byte>& data) {
        if (data.size() != 1) return std::unexpected("Expected one pixel");
        auto texture = std::make_shared<Texture>();
        texture->setPixel(data.front());
        return texture;
    }
};

void registry(const fs::path& file) {
    int saves = 0;
    ResourceManager manager;
    auto original = std::make_shared<Asset>();
    CHECK(original->identity.setName("tile"));
    CHECK(manager.addResource<Asset>(original, [&](Asset& asset) {
        ++saves;
        CHECK(take(manager.getResource<Asset>(asset.identity.getNameHash())).get() == &asset);
        return asset.identity.setName("saved");
    }));
    CHECK(!manager.addResource(original));
    std::weak_ptr<Asset> lifetime = original;
    original.reset();
    auto asset = take(manager.getResource<Asset>(hash_string("tile")));
    CHECK(lifetime.lock() == asset);

    Texture source;
    source.setPixel(std::byte{7});
    CHECK(ResourceManager::saveResource(source, file));
    auto texture = take(ResourceManager::loadResource<Texture>(file));
    CHECK(texture->pixel() == std::byte{7});
    CHECK(texture->identity.setName("tile"));
    texture->identity.setPath(file.string());
    CHECK(!manager.getResource<Texture>(hash_string("tile")));
    CHECK(manager.addResource(texture));
    CHECK(take(manager.getResource<Texture>(hash_string("tile"))) == texture);

    CHECK(asset->identity.setName("wall"));
    CHECK(!manager.getResource<Asset>(hash_string("tile")));
    CHECK(take(manager.getResource<Texture>(hash_string("tile"))) == texture);
    CHECK(manager.renameResource<Asset>(hash_string("wall"), "floor"));
    CHECK(asset->identity.getName() == "floor" && asset->identity.getNameHash() == hash_string("floor"));
    CHECK(!manager.getResource<Asset>(hash_string("wall")));
    auto other = std::make_shared<Asset>();
    CHECK(other->identity.setName("floor"));
    CHECK(!manager.addResource(other));
    CHECK(other->identity.setName("occupied"));
    CHECK(manager.addResource(other));
    CHECK(!asset->identity.setName("occupied"));
    CHECK(!manager.renameResource<Asset>(hash_string("floor"), "occupied"));
    CHECK(asset->identity.getName() == "floor");
    CHECK(take(manager.getResource<Asset>(hash_string("floor"))) == asset);
    CHECK(take(manager.getResource<Asset>(hash_string("occupied"))) == other);
    CHECK(manager.removeResource<Asset>(hash_string("occupied")));
    CHECK(!manager.getResource<Asset>(hash_string("occupied")));

    texture->setPixel(std::byte{9});
    CHECK(manager.saveAllResources());
    CHECK(saves == 1 && take(manager.getResource<Asset>(hash_string("saved"))) == asset);
    CHECK(take(ResourceManager::loadResource<Texture>(file))->pixel() == std::byte{9});
    texture->setPixel(std::byte{11});
    manager.unloadResources();
    CHECK(!manager.getResource<Asset>(hash_string("saved")));
    CHECK(!manager.getResource<Texture>(hash_string("tile")));
    CHECK(saves == 1 && texture->pixel() == std::byte{11});
    CHECK(take(ResourceManager::loadResource<Texture>(file))->pixel() == std::byte{9});
    CHECK(texture->identity.setName("detached"));
    CHECK(manager.addResource(texture));
    asset.reset();
    CHECK(lifetime.expired());
}

void batchRegistration() {
    ResourceManager manager;
    CHECK(manager.addResources<Asset>({}));
    auto a = std::make_shared<Asset>();
    auto b = std::make_shared<Asset>();
    auto c = std::make_shared<Asset>();
    CHECK(a->identity.setName("a"));
    CHECK(b->identity.setName("b"));
    CHECK(!manager.addResources<Asset>(std::array{a, b, a}));
    CHECK(!manager.addResources<Asset>(std::array{a, std::shared_ptr<Asset>{}}));
    CHECK(!manager.addResources<Asset>(std::array{a, c}));
    CHECK(c->identity.setName("b"));
    CHECK(!manager.addResources<Asset>(std::array{a, b, c}));
    CHECK(manager.addResource(c));
    CHECK(!manager.addResources<Asset>(std::array{a, b}));
    CHECK(!manager.addResources<Asset>(std::array{a, c}));
    CHECK(!manager.getResource<Asset>(hash_string("a")));
    CHECK(take(manager.getResource<Asset>(hash_string("b"))) == c);
    CHECK(manager.removeResource<Asset>(hash_string("b")));
    CHECK(c->identity.setName("c"));

    ResourceManager other;
    std::barrier start{2};
    bool reverse = false;
    std::jthread worker([&] {
        start.arrive_and_wait();
        reverse = other.addResources<Asset>(std::array{c, b, a}).has_value();
    });
    start.arrive_and_wait();
    bool forward = manager.addResources<Asset>(std::array{a, b, c}).has_value();
    worker.join();
    CHECK(!(forward && reverse));
    if (!forward && !reverse) {
        for (const auto& item : {a, b, c}) {
            CHECK(!manager.getResource<Asset>(item->identity.getNameHash()));
            CHECK(!other.getResource<Asset>(item->identity.getNameHash()));
        }
        CHECK(manager.addResources<Asset>(std::array{a, b, c}));
        forward = true;
    }
    auto& winner = forward ? manager : other;
    auto& loser = forward ? other : manager;
    for (const auto& item : {a, b, c}) {
        CHECK(take(winner.getResource<Asset>(item->identity.getNameHash())) == item);
        CHECK(!loser.getResource<Asset>(item->identity.getNameHash()));
    }
    CHECK(b->identity.setName("renamed"));
    CHECK(take(winner.getResource<Asset>(hash_string("renamed"))) == b);
    CHECK(!winner.getResource<Asset>(hash_string("b")));
    winner.unloadResources();
    CHECK(loser.addResources<Asset>(std::array{a, b, c}));
}

void fingerprintCollisions() {
    ResourceManager manager;
    std::vector<std::shared_ptr<Asset>> items;
    for (unsigned i = 0; items.size() < 265; ++i) {
        const auto name = "tag-" + std::to_string(i);
        if (hash_string(name) % 1024 != 0) continue;
        auto item = std::make_shared<Asset>();
        CHECK(item->identity.setName(name));
        items.push_back(item);
    }
    CHECK(manager.addResource(items.front()));
    CHECK(manager.addResources<Asset>(std::span(items).subspan(1)));
    for (const auto& item : items)
        CHECK(take(manager.getResource<Asset>(item->identity.getNameHash())) == item);
    for (std::size_t i = 0; i < items.size(); i += 2)
        CHECK(manager.removeResource<Asset>(items[i]->identity.getNameHash()));
    for (std::size_t i = 1; i < items.size(); i += 2)
        CHECK(take(manager.getResource<Asset>(items[i]->identity.getNameHash())) == items[i]);
}

void concurrentRegistry() {
    ResourceManager manager;
    auto anchor = std::make_shared<Asset>();
    CHECK(anchor->identity.setName("old"));
    CHECK(manager.addResource(anchor, [&](Asset& asset) -> ResourceStatus {
        manager.unloadResources();
        CHECK(asset.identity.setName("anchor"));
        return manager.addResource(anchor);
    }));
    CHECK(manager.saveAllResources());

    std::barrier start{5};
    std::atomic_int winners{};
    std::vector<std::jthread> writers;
    for (int i = 0; i < 4; ++i) {
        writers.emplace_back([&, i] {
            const auto first = "first-" + std::to_string(i);
            const auto second = "second-" + std::to_string(i);
            auto item = std::make_shared<Asset>();
            CHECK(item->identity.setName("shared"));
            std::array<std::shared_ptr<Asset>, 8> group;
            for (std::size_t n = 0; n < group.size(); ++n) {
                group[n] = std::make_shared<Asset>();
                CHECK(group[n]->identity.setName(first + "-" + std::to_string(n)));
            }
            start.arrive_and_wait();
            CHECK(manager.addResources<Asset>(group));
            if (manager.addResource(item)) ++winners;
            item = std::make_shared<Asset>();
            for (int n = 0; n < 128; ++n) {
                CHECK(item->identity.setName(first));
                CHECK(manager.addResource(item));
                CHECK(manager.renameResource<Asset>(hash_string(first), second));
                CHECK(!manager.getResource<Asset>(hash_string(first)));
                CHECK(take(manager.getResource<Asset>(hash_string(second))) == item);
                CHECK(manager.removeResource<Asset>(hash_string(second)));
            }
            for (const auto& member : group)
                CHECK(take(manager.getResource<Asset>(member->identity.getNameHash())) == member);
        });
    }
    start.arrive_and_wait();
    for (int n = 0; n < 1024; ++n)
        CHECK(take(manager.getResource<Asset>(hash_string("anchor"))) == anchor);
    writers.clear();
    CHECK(winners == 1 && manager.getResource<Asset>(hash_string("shared")));
}

void singleFlight(ResourceManager& manager, const fs::path& file) {
    struct Gate {
        std::atomic_uint64_t calls{};
        std::latch started{1}, finish{1};
    } gate;
    const auto request = [&](bool refresh) {
        auto version = [](void* data) noexcept {
            auto& state = *static_cast<Gate*>(data);
            const auto count = ++state.calls;
            if (count == 1) state.started.count_down();
            state.finish.wait();
            return count;
        };
        auto snapshot = take(refresh ? manager.readFile(file, version, &gate)
                                     : manager.readFileOnce(file, version, &gate));
        CHECK(snapshot->version == 1 && snapshot->bytes == "changed");
        CHECK(take(manager.cachedFile(file)) == snapshot);
    };
    CHECK(manager.invalidateFile(file));
    std::vector<std::jthread> readers;
    readers.emplace_back(request, true);
    gate.started.wait();
    CHECK(!manager.cachedFile(file));
    for (int i = 0; i < 4; ++i) readers.emplace_back(request, i % 2 != 0);
    gate.finish.count_down();
    readers.clear();
    CHECK(gate.calls == 1);

    CHECK(manager.invalidateFile(file));
    Gate previous;
    std::jthread stale([&] {
        const auto failVersion = [](void* data) noexcept -> std::uint64_t {
            auto& state = *static_cast<Gate*>(data);
            state.started.count_down();
            state.finish.wait();
            return 0;
        };
        CHECK(!manager.readFile(file, failVersion, &previous));
    });
    previous.started.wait();
    CHECK(manager.invalidateFile(file));
    const auto fresh = take(manager.readFile(file));
    previous.finish.count_down();
    stale.join();
    CHECK(take(manager.cachedFile(file)) == fresh);
}

void cache(const fs::path& root) {
    ResourceManager manager;
    const auto file = root / "binary";
    const auto write = [&](std::string_view bytes) {
        std::ofstream stream(file, std::ios::binary);
        stream.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
        stream.close();
        CHECK(stream.good());
    };
    CHECK(!manager.readFile(root / "missing"));
    write("");
    const auto empty = take(manager.readFile(file));
    CHECK(empty->bytes.empty() && empty->version != 0);
    CHECK(!ResourceManager::loadResource<Texture>(file));

    std::uint64_t sequence = 100;
    auto next = [](void* context) noexcept { return ++*static_cast<std::uint64_t*>(context); };
    const auto read = [&] { return take(manager.readFile(file, next, &sequence)); };
    const std::string binary("a\0b", 3);
    write(binary);
    const auto first = read();
    CHECK(first->bytes == binary && first->version == 101);
    CHECK(read()->version == first->version && sequence == 101);
    CHECK(manager.invalidateFile(file));
    CHECK(!manager.cachedFile(file));
    const auto fresh = read();
    CHECK(fresh->bytes == binary && fresh->version == 102);
    write("changed");
    CHECK(take(manager.cachedFile(file)) == fresh);
    CHECK(take(manager.readFileOnce(file, next, &sequence)) == fresh && sequence == 102);
    const auto changed = read();
    CHECK(changed->bytes == "changed" && changed->version == 103);
    CHECK(first->bytes == binary && first->version == 101);
    singleFlight(manager, file);

    const auto manual = root / "manual";
    const auto alias = root / "alias";
    std::ofstream(manual, std::ios::binary) << "initial";
    auto frozen = take(manager.readFileOnce(manual, next, &sequence));
    const auto linked = take(manager.readFileOnce(manual, next, &sequence, alias));
    CHECK(take(manager.cachedFile(alias)) == linked);
    std::error_code ec;
    CHECK(fs::remove(manual, ec) && !ec);
    CHECK(take(manager.readFileOnce(manual, next, &sequence)) == frozen);
    CHECK(!manager.readFile(manual, next, &sequence));
    CHECK(manager.invalidateFile(manual));
    CHECK(!manager.readFileOnce(manual, next, &sequence));
    CHECK(take(manager.readFileOnce(manual, next, &sequence, alias)) == linked);
    std::ofstream(manual, std::ios::binary) << "replacement";
    const auto replacement = take(manager.readFileOnce(manual, next, &sequence));
    CHECK(replacement->bytes == "replacement" && replacement->version != frozen->version);
    CHECK(frozen->bytes == "initial");
    CHECK(manager.invalidateFile(alias));
    CHECK(take(manager.readFileOnce(manual, next, &sequence, alias))->bytes == "replacement");
    CHECK(fs::remove(manual, ec) && !ec);

    std::barrier start{5};
    std::vector<std::jthread> readers;
    for (int i = 0; i < 4; ++i) {
        readers.emplace_back([&] {
            start.arrive_and_wait();
            for (int n = 0; n < 256; ++n) {
                const auto snapshot = take(manager.readFile(file));
                CHECK(snapshot->bytes == "changed" && snapshot->version != 0);
            }
        });
    }
    start.arrive_and_wait();
    for (int n = 0; n < 256; ++n) CHECK(manager.invalidateFile(file));
}
}

int main() {
    CHECK(fnv1a_32("hello", 5) == 0x4f9f2cabU);
    CHECK(fnv1a_64("hello", 5) == 0xa430d84680aabd0bULL);
    CHECK(hash_string("hello") == 0xa430d84680aabd0bULL);
    const fs::path root{"resource-test-data"};
    std::error_code error;
    fs::create_directories(root, error);
    CHECK(!error);
    plainObjects(root / "count.txt");
    ownership(root / "ownership.txt");
    snapshots(root / "snapshots.txt");
    registry(root / "pixel.bin");
    batchRegistration();
    fingerprintCollisions();
    concurrentRegistry();
    cache(root);
}
