#include "Check.hpp"
#include <Alpha/Engine/ResourceInjector.hpp>

namespace {
using namespace Alpha::Engine;

struct Camera {
    int fov{};
    std::string secret;
};

class Player {
    std::shared_ptr<const Camera> main;
    std::weak_ptr<Camera> map;
    Camera* current{};
    ResourceManager* registry{};
    RuntimeResources* resources{};
    int level = 7;
public:
    bool matches(ResourceManager& manager, const Camera* a, const Camera* b) const {
        return registry == &manager && main.get() == a && map.lock().get() == b && current == b &&
            level == 7 && resources;
    }
    RuntimeResources& files() const { return *resources; }
};

struct Observer { Camera* camera{}; };
struct Local {
    Camera* camera{};
    int points{};
};
struct Explicit {
    [[=Alpha::inject]] Camera* required{};
    Camera* ordinary{};
};

void discovery() {
    ResourceManager manager(ResourceMemory::dynamic());
    ResourceInjector di(manager);
    Observer empty;
    auto none = MUST(di.resolve(empty, "empty"));
    CHECK(!empty.camera);
    auto counter = MUST(di.emplace<int>("counter", 42));
    CHECK(manager.memory().stats().used == sizeof(int));
    auto second = MUST(di.addResource("second", 43));
    CHECK(*second == 43 && manager.memory().stats().used == 2 * sizeof(int));
    struct Counter { int* counter{}; };
    CHECK(MUST(di.emplace<Counter>("ui"))->counter == counter.get());
    Explicit strict;
    CHECK_ERROR(di.resolve(strict, "strict"));
    auto a = MUST(manager.create<Camera>("main", 75, "private-camera"));
    auto selected = MUST(di.resolve(strict, "strict"));
    CHECK(strict.required == a.get() && !strict.ordinary);

    auto b = MUST(manager.create<Camera>("mini", 40, "another-camera"));
    CHECK_ERROR(di.resolve(empty, "empty"));
    CHECK(!empty.camera);
    MUST(di.bind("empty", "camera", "mini"));
    auto hold = MUST(di.resolve(empty, "empty"));
    CHECK(empty.camera == b.get());
    MUST(manager.removeResource<Camera>("mini"));
    b.reset();
    CHECK(empty.camera->fov == 40);
    CHECK_ERROR(di.resolve(empty, "empty"));
    auto next = MUST(manager.create<Camera>("mini", 55, "new-camera"));
    auto refreshed = MUST(di.resolve(empty, "empty"));
    CHECK(empty.camera == next.get());
    auto named = MUST(manager.create<Camera>("camera", 90, "named-camera"));
    auto autoNamed = MUST(di.addResource("another", Observer{}));
    CHECK(autoNamed->camera == named.get());

    struct Pair { Camera* camera{}; std::shared_ptr<Camera> missing; };
    Pair pair;
    MUST(di.bind("pair", "missing", "another"));
    CHECK_ERROR(di.resolve(pair, "pair"));
    CHECK(!pair.camera && !pair.missing);
    MUST(di.bind("pair", "missing", "mini"));
    MUST(di.bind("pair", "typo", "main"));
    CHECK_ERROR(di.resolve(pair, "pair"));
    CHECK(!pair.camera && !pair.missing);

    auto duplicate = std::make_shared<Observer>();
    CHECK_ERROR(di.addResource("another", duplicate));
    CHECK(!duplicate->camera);
    MUST(manager.removeResource<Camera>("camera"));
    named.reset();
    CHECK(autoNamed->camera->fov == 90);
}

void borrowedSnapshot() {
    struct Linked {
        Linked* self{};
        int* score{};
        Camera* camera{};
    };
    ResourceManager manager;
    ResourceInjector di(manager);
    auto registered = MUST(di.emplace<Camera>("main", 81, "registered"));
    auto alternative = MUST(di.emplace<Camera>("other", 73, "alternative"));
    {
        int points = 42;
        Linked local{nullptr, &points, registered.get()};
        local.self = &local;
        auto owned = MUST(di.addResource("object", local));
        CHECK(owned.get() != &local && owned->score != &points);
        points = 56;
    }
    auto owned = MUST(manager.getResource<Linked>("object"));
    CHECK(owned->self == owned.get() && *owned->score == 42 && owned->camera == registered.get());
    MUST(manager.removeResource<Camera>("main"));
    registered.reset();
    CHECK(owned->camera->fov == 81);
}

void weakSelf() {
    struct Node { std::weak_ptr<Node> self; Camera* camera{}; };
    ResourceManager manager;
    ResourceInjector di(manager);
    auto main = MUST(di.emplace<Camera>("main", 73, "main"));
    std::weak_ptr<Camera> lifetime = main;
    auto local = std::make_shared<Node>();
    local->self = local;
    auto snapshot = MUST(di.addResource("node", *local));
    auto throughSelf = snapshot->self.lock();
    CHECK(throughSelf == snapshot);
    manager.unloadResources();
    main.reset();
    snapshot.reset();
    CHECK(!lifetime.expired() && throughSelf->camera->fov == 73);
    throughSelf.reset();
    CHECK(lifetime.expired());
}

void archive(Runtime& runtime, const std::string& extension) {
    const std::string file = "player-injected." + extension;
    ResourceManager manager;
    auto main = MUST(manager.create<Camera>("main", 75, "outside-the-archive"));
    auto map = MUST(manager.create<Camera>("map", 40, "outside-the-archive"));
    {
        ResourceInjector di(manager, runtime.resources());
        MUST(di.bind("hero", "current", "map"));
        auto player = MUST(di.addResource("hero", Player{}, file));
        CHECK(player->matches(manager, main.get(), map.get()));
        MUST(player->files().save("count.asav", 123));
    }
    MUST(manager.saveAllResources());
    CHECK(!MUST(readDocumentFile(file)).contains("outside-the-archive"));
    auto prior = MUST(manager.getResource<Player>("hero"));
    CHECK(prior->matches(manager, main.get(), map.get()));
    CHECK(MUST(prior->files().load<int>("count.asav")) == 123);
    MUST(manager.removeResource<Camera>("map"));
    map.reset();

    ResourceInjector reader(manager, runtime.resources());
    CHECK_ERROR(reader.load<Player>(file));
    auto replacement = MUST(manager.create<Camera>("map", 60, "replacement"));
    auto restored = MUST(reader.load<Player>(file));
    CHECK(restored->matches(manager, main.get(), replacement.get()));
    CHECK(MUST(restored->files().load<int>("count.asav")) == 123);
    ResourceInjector missingService(manager);
    CHECK_ERROR(missingService.load<Player>(file));

    const std::string standalone = "local-injected." + extension;
    Camera local{88, "game-owned"};
    Local localPlayer{&local, 54};
    auto lease = MUST(reader.resolve(localPlayer, "local"));
    CHECK(localPlayer.camera == &local);
    MUST(reader.save(standalone, localPlayer, "local"));
    auto restoredLocal = MUST(reader.load<Local>(standalone));
    CHECK(restoredLocal->points == 54 && restoredLocal->camera && restoredLocal->camera != &local);
    CHECK(restoredLocal->camera->secret == "game-owned");

    const std::string existing = "attached." + extension;
    Observer prefilled{main.get()};
    MUST(reader.save(existing, prefilled, "attached"));
    CHECK(!MUST(readDocumentFile(existing)).contains("outside-the-archive"));
    auto bound = MUST(reader.load<Observer>(existing));
    CHECK(bound->camera == main.get());
    manager.unloadResources();
    main.reset();
    const auto* active = replacement.get();
    replacement.reset();
    CHECK(bound->camera->fov == 75);
    CHECK(restored->matches(manager, bound->camera, active));
}
}

int main(int argc, char** argv) {
    CHECK(argc == 2);
    discovery();
    borrowedSnapshot();
    weakSelf();
    std::error_code error;
    const auto root = std::filesystem::current_path() / "injection-assets";
    std::filesystem::create_directories(root, error);
    CHECK(!error);
    auto runtime = MUST(Runtime::create({.workers = 2, .assetRoot = root, .headless = true}));
    MUST(runtime.loadModule(argv[1]));
    for (auto format : {"asav", "json", "cbor"}) archive(runtime, format);
}
