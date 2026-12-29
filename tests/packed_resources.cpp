#include "Check.hpp"
#include <Alpha/Engine/GameAudio.hpp>
#include <Alpha/Engine/GameMaterial.hpp>
#include <Alpha/Engine/Material.hpp>
#include <Alpha/Engine/RuntimeResources.hpp>
#include <Alpha/Engine/detail/WorldReader.hpp>
#include <array>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <optional>
#include <thread>
#include <vector>

using namespace Alpha::Engine;
namespace fs = std::filesystem;

namespace {
std::string pack;
struct Level { int score; bool complete; };
struct Paint { unsigned rgb; };
struct GraphNode {
    std::string name;
    std::vector<GraphNode*> links;
    std::optional<const GraphNode*> selected;
};
struct GraphPart { int id; int* alias; };

template<unsigned Id>
class alignas(64) GraphValue {
    unsigned marker_{Id};
public:
    unsigned* log{};
    ~GraphValue() { *log = *log * 10 + marker_; }
};

void arena() {
    static_assert(!std::is_standard_layout_v<GraphValue<1>>);
    unsigned log{};
    {
        detail::PackedGraphArena storage;
        auto* first = MUST(storage.emplace<GraphValue<1>>());
        first->log = &log;
        CHECK(reinterpret_cast<std::uintptr_t>(first) % alignof(GraphValue<1>) == 0);
        const auto mark = storage.used();
        MUST(storage.emplace<GraphValue<2>>())->log = &log;
        MUST(storage.emplace<GraphValue<3>>())->log = &log;
        storage.rewind(mark);
        CHECK(log == 32 && storage.used() == 1 && first->log == &log);
        storage.rewind(mark);
        MUST(storage.emplace<GraphValue<4>>())->log = &log;
    }
    CHECK(log == 3241);
}

bool hasPackedAsset(Paint*, const char* key) { return !std::strcmp(key, "materials/red.mat"); }
Result<Paint> packedAsset(Paint*, const char*) { return Paint{0xff0000}; }

void makePack(const char* path, Level value) {
    unsigned char sector[2048]{};
    const unsigned length = std::strlen(path), offset = 40 + length;
    const auto size = MUST(saveFixed(sector + offset, 2044 - offset, value));
    std::memcpy(sector, "APK2", 4);
    auto put = [&](unsigned index, unsigned word) { fixed_detail::write(sector + index, word); };
    put(4, offset + size);
    put(8, 1);
    put(12, offset);
    put(16, fixed_detail::hash(path));
    put(20, 40);
    put(24, length);
    put(28, offset);
    put(32, size);
    std::memcpy(sector + 40, path, length);
    unsigned crc = ~0u;
    for (unsigned i = 0; i < 2044; ++i) {
        crc ^= sector[i];
        for (unsigned bit = 0; bit < 8; ++bit) crc = (crc >> 1) ^ ((crc & 1) ? 0xedb88320u : 0);
    }
    put(2044, ~crc);
    CHECK(std::ofstream(pack, std::ios::binary).write(reinterpret_cast<const char*>(sector), sizeof(sector)));
}

struct AsyncReader {
    AsyncReader& jobs() { return *this; }
    auto submit(auto task) { return std::async(std::launch::async, std::move(task)); }
};

void packedJob() {
    constexpr const char* key = "data/level.bin";
    makePack(key, Level{67, true});
    AsyncReader runtime;
    detail::WorldReader reader;
    detail::RegionRecord file;
    struct Path { const char* path; };
    MUST(reader.index(runtime, std::array{Path{key}}, &file));
    std::vector<unsigned char> staged(file.bytes);
    const auto main = std::this_thread::get_id();
    Level value{};
    MUST(reader.begin(runtime, key, file, staged.data(), [&](const void* data, unsigned length) -> Status {
        CHECK(std::this_thread::get_id() != main);
        return loadFixed(data, length, value);
    }));
    while (!MUST(reader.poll(file, staged.data()))) std::this_thread::yield();
    CHECK(value.score == 67 && value.complete);
    MUST(reader.begin(runtime, key, file, staged.data(), [](const void*, unsigned) -> Status {
        return fail("Decode failed");
    }));
    auto failed = reader.poll(file, staged.data());
    while (failed && !*failed) {
        std::this_thread::yield();
        failed = reader.poll(file, staged.data());
    }
    CHECK(!failed && failed.error() == "Decode failed");
}

void slots() {
    const fs::path path = "saves/progress.asav";
    auto encode = [](void* bytes, unsigned capacity) { return saveFixed(bytes, capacity, Level{100, true}); };
    Level loaded{};
    auto decode = [&](const void* bytes, unsigned size) { return loadFixed(bytes, size, loaded); };
    CHECK_ERROR(detail::PackedSlots::decode(path, decode));
    MUST(detail::PackedSlots::encode(path, encode));
    MUST(detail::PackedSlots::decode("saves/progress.asav", decode));
    CHECK(loaded.score == 100 && loaded.complete);

    std::string physical;
    for (const auto& entry : fs::directory_iterator(".")) {
        const auto file = entry.path().stem().string();
        if (file.starts_with("BAALPHA-S")) physical = file.substr(8);
    }
    CHECK(physical.size() == 11);
    CHECK_ERROR(detail::PackedSlots::encode(physical, encode));
    CHECK_ERROR(detail::PackedSlots::decode(physical, decode));
    MUST(detail::PackedSlots::decode(path, decode));
    MUST(detail::PackedSlots::encode("ORIGINAL", encode));
    MUST(GameSlot::decode("ORIGINAL", decode));
    MUST(GameSlot::encode("ORIGINAL", encode));
    MUST(detail::PackedSlots::decode("ORIGINAL", decode));
    CHECK_ERROR(detail::PackedSlots::encode(std::string("bad\0key", 7), encode));
}

void graphs() {
    const auto path = "saves/map.graph";
    GraphNode a{"entry"}, b{"exit"};
    a.links = {&a, &b, nullptr};
    a.selected = &b;
    b.links = {&a};
    std::shared_ptr<GraphNode> held;
    {
        GameJobs jobs;
        detail::SceneResources cache;
        RuntimeResources resources{cache, jobs};
        auto old = MUST(resources.add(path, 13));
        CHECK_ERROR(resources.saveAsync(path, a).get());
        CHECK(resources.get(old) && MUST(resources.load<int>(path)) == 13);
        MUST(resources.unload(path));
        auto task = resources.saveAsync(path, a);
        b.name = "changed";
        MUST(task.get());
        auto root = MUST(resources.load<GraphNode>(path));
        static_assert(std::is_same_v<decltype(root), std::shared_ptr<GraphNode>>);
        CHECK(root->links.size() == 3 && root->links[0] == root.get() && !root->links[2]);
        CHECK(root->selected && *root->selected == root->links[1] && root->links[1]->name == "exit");
        CHECK(root->links[1]->links[0] == root.get() && !root->links[1]->selected);
        CHECK(MUST(resources.loadShared<GraphNode>(path)) == root);
        CHECK(MUST(resources.loadAsync<GraphNode>(path).get()) == root);
        CHECK_ERROR(resources.load<Level>(path));
        CHECK_ERROR(resources.save(path, Level{}));
        auto watcher = MUST(resources.watch<GraphNode>(path));
        CHECK(watcher.current() == root);
        auto handle = MUST(resources.handle<GraphNode>(path));
        CHECK(*resources.get(handle) == root);
        MUST(resources.saveAsync(path, a).get());
        CHECK(!resources.get(handle));
        held = MUST(resources.loadSharedAsync<GraphNode>(path).get());
        CHECK(held != root && held->links[1]->name == "changed" && root->links[1]->name == "exit");
        CHECK(watcher.current() == held && watcher.error().empty());
        a.name.assign(GameSlot::capacity, 'x');
        CHECK_ERROR(resources.saveAsync(path, a).get());
        CHECK(MUST(resources.load<GraphNode>(path)) == held);
        MUST(resources.unload(path));
        CHECK_ERROR(resources.load<Level>(path));
        CHECK(MUST(resources.load<GraphNode>(path))->name == "entry");
        a.name = "memory";
        auto added = MUST(resources.add("graph", a));
        CHECK(MUST(resources.load<GraphNode>("graph")) == *resources.get(added));
        auto clone = *resources.get(added);
        CHECK(clone->links[0] == clone.get() && clone->links[1]->links[0] == clone.get());
        GraphPart part{7};
        part.alias = &part.id;
        CHECK_ERROR(resources.save("part", part));
        CHECK_ERROR(resources.add("part", part));
        const char* text = "level";
        CHECK_ERROR(resources.save("borrowed", text));
        std::array<GraphNode, 48> ring{};
        for (unsigned i = 0; i < ring.size(); ++i) ring[i].links = {&ring[(i + 1) % ring.size()]};
        MUST(resources.save("ring", ring.front()));
        auto cycle = MUST(resources.load<GraphNode>("ring"));
        auto* cursor = cycle.get();
        for (unsigned i = 0; i < ring.size(); ++i) cursor = cursor->links[0];
        CHECK(cursor == cycle.get());
    }
    CHECK(held->name == "entry" && held->links[1]->links[0] == held.get());
}

void resources() {
    GameJobs jobs;
    detail::SceneResources state;
    RuntimeResources resources(state, jobs);
    const auto sound = MUST(resources.add("ping", Sound{27}));
    CHECK(resources.get(sound)->address == 27);
    CHECK(MUST(resources.load<Sound>("ping")).address == 27);
    CHECK_ERROR(resources.load<Level>("ping"));
    CHECK_ERROR(resources.save("ping", Level{1, false}));
    auto held = MUST(resources.loadShared<Sound>("ping"));
    CHECK(resources.memory().stats().allocations == 1);
    MUST(resources.unload("ping"));
    CHECK(!resources.get(sound) && held->address == 27);
    CHECK_ERROR(resources.unload("ping"));

    using Atlas = GameMaterial<16>;
    const auto material = MUST(resources.emplace<Atlas>("mat"));
    CHECK(MUST(resources.load<Atlas>("mat")) == resources.get(material));
    CHECK_ERROR(resources.load<Atlas>("missing"));

    constexpr auto surface = "materials/surface.mat";
    Material sample{.texture = "ship.amaterial", .g = .25f};
    MUST(resources.save(surface, sample));
    auto surfaceAsset = resources.load<Material>(surface);
    static_assert(std::is_same_v<decltype(surfaceAsset), Result<Asset<Material>>>);
    CHECK(surfaceAsset && *surfaceAsset && (*surfaceAsset)->texture == sample.texture);
    CHECK(surfaceAsset->get() == MUST(resources.load<Material>(surface)).get());
    MUST(resources.unload(surface));
    CHECK((**surfaceAsset).g == .25f && surfaceAsset->version() != MUST(resources.load<Material>(surface)).version());

    const auto key = "data/level.bin";
    makePack(key, Level{10, false});
    const auto red = MUST(resources.load<Paint>("materials/red.mat"));
    static_assert(std::is_same_v<decltype(red), const Asset<Paint>>);
    CHECK(red && red.version() && red->rgb == 0xff0000);
    CHECK(MUST(resources.load<Paint>("materials/red.mat")).get() == red.get());
    auto paint = MUST(resources.watch<Paint>("materials/red.mat"));
    CHECK(paint.current().get() == red.get());
    CHECK_ERROR(resources.load<Paint>("materials/unknown.mat"));
    MUST(resources.save("materials/red.mat", Paint{0x0000ff}));
    auto blue = MUST(resources.loadAsync<Paint>("materials/red.mat").get());
    CHECK(blue->rgb == 0x0000ff && red->rgb == 0xff0000 && blue.version() != red.version());
    CHECK(paint.current().get() == blue.get() && paint.error().empty());
    MUST(resources.unload("materials/red.mat"));
    const auto next = MUST(resources.loadShared<Paint>("materials/red.mat"));
    CHECK(next->rgb == 0x0000ff && next.version() != blue.version() && next.get() != blue.get());
    CHECK(blue->rgb == 0x0000ff);
    auto entered = MUST(resources.add("cached.mat", Paint{0x00ff00}));
    CHECK(MUST(resources.handle<Paint>("cached.mat")) == entered);
    CHECK(MUST(resources.load<Paint>("cached.mat")).get() == resources.get(entered)->get());
    CHECK(MUST(resources.load<Level>(fs::path("data/./level.bin"))).score == 10);
    CHECK_ERROR(resources.load<unsigned>(key));
    auto watch = MUST(resources.watch<Level>(key));
    auto old = watch.current();
    MUST(resources.saveAsync(std::string(key), Level{20, true}).get());
    CHECK(MUST(resources.loadAsync<Level>(key).get()).score == 20);
    CHECK(watch.current()->score == 20 && watch.error().empty() && old->score == 10);
    auto pinned = MUST(resources.loadSharedAsync<Level>(key).get());
    MUST(resources.unload(std::string_view(key)));
    MUST(resources.save(key, Level{30, false}));
    CHECK(pinned->score == 20 && pinned->complete && watch.current()->score == 30);
    CHECK_ERROR(resources.loadAsync<Level>(std::string("bad\0name", 8)).get());
    CHECK_ERROR(resources.load<Level>(nullptr));
    CHECK_ERROR(resources.save("", Level{}));
    CHECK_ERROR(resources.save("../outside", Level{}));
    CHECK_ERROR(resources.save("/absolute", Level{}));
    CHECK_ERROR(resources.load<Level>("no-such-asset"));
    CHECK_ERROR(resources.save(key, std::string(GameSlot::capacity, 'x')));
    CHECK(MUST(resources.load<Level>(key)).score == 30);
    MUST(resources.save("saves/progress.asav", Level{40, true}));
    Level loaded{};
    MUST(detail::PackedSlots::decode("saves/progress.asav", [&](const void* data, unsigned size) {
        return loadFixed(data, size, loaded);
    }));
    CHECK(loaded.score == 100 && MUST(resources.load<Level>("saves/progress.asav")).score == 40);
    MUST(resources.unload(key));
    auto handle = MUST(resources.add(key, Level{5, false}));
    CHECK(MUST(resources.load<Level>(key)).score == 5);
    MUST(resources.save(key, Level{50, false}));
    CHECK(!resources.get(handle) && MUST(resources.load<Level>(key)).score == 50);

    std::thread workers[4];
    for (int i = 0; i < 4; ++i) workers[i] = std::thread([resources, i] {
        for (int n = 0; n < 100; ++n) {
            const auto name = std::to_string(i * 100 + n);
            MUST(resources.add(name, i));
            CHECK(MUST(resources.load<int>(name)) == i);
        }
    });
    for (auto& worker : workers) worker.join();
    CHECK_ERROR(RuntimeResources{}.load<Level>(key));
    CHECK_ERROR(RuntimeResources{}.loadAsync<Level>(key).get());

    RuntimeResources expired;
    Asset<Paint> retained;
    {
        GameJobs localJobs;
        detail::SceneResources local;
        expired = {local, localJobs};
        MUST(expired.add("bound", Level{99, true}));
        pinned = MUST(expired.loadSharedAsync<Level>("bound").get());
        retained = MUST(expired.loadAsync<Paint>("materials/red.mat").get());
    }
    CHECK(pinned->score == 99);
    CHECK(retained && retained->rgb == 0x0000ff);
    CHECK_ERROR(expired.load<Level>(key));
    CHECK_ERROR(expired.loadAsync<Level>(key).get());
    CHECK_ERROR(expired.saveAsync(key, Level{}).get());
    CHECK_ERROR(expired.loadSharedAsync<Level>(key).get());
}
}

const char* GameAssets::defaultArchive() noexcept { return pack.c_str(); }

int main() {
    const auto cwd = fs::current_path();
    const auto directory = cwd / ("packed-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    CHECK(fs::create_directory(directory));
    fs::current_path(directory);
    pack = (directory / "test.pak").string();
    packedJob();
    slots();
    resources();
    arena();
    graphs();
    fs::current_path(cwd);
    fs::remove_all(directory);
}
