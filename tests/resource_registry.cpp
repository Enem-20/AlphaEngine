#include "Check.hpp"
#include <Alpha/Engine/ResourceManager.hpp>

#include <filesystem>
#include <string>
#include <tuple>

namespace {
class Player {
    std::string name;
    int health = 100;
public:
    Player(std::string n, int hp) : name(std::move(n)), health(hp) {}
    void heal() { ++health; }
    int hp() const { return health; }
    const std::string& title() const { return name; }
#if !ALPHA_HAS_STATIC_REFLECTION
    Player() = default;
    static auto fields(auto& self) { return std::tie(self.name, self.health); }
#endif
};

struct Score {
    int points;
};

void snapshots() {
    struct Link { int* target; Link* self; };
    struct Handle { void* value; };
    ResourceManager registry;
    {
        int points = 53;
        Link local{&points, nullptr};
        local.self = &local;
        MUST(registry.addSnapshot("snapshot", std::ref(local), "snapshot.asav"));
        MUST(registry.addResource("opaque", Handle{nullptr}));
    }
    CHECK(!MUST(registry.getResource<Handle>("opaque"))->value);
    auto current = MUST(registry.getResource<Link>("snapshot"));
    CHECK(current->self == current.get() && *current->target == 53);
    MUST(registry.saveAllResources());
    auto saved = MUST(ResourceManager::loadResource<Link>("snapshot.asav"));
    CHECK(saved->self == saved.get() && *saved->target == 53 && saved->target != current->target);
}

void roundTrip(const std::filesystem::path& file) {
    ResourceManager registry;
    auto player = MUST(registry.create<Player>("hero", "Alex", 75));
    auto score = std::make_shared<Score>(42);
    MUST(registry.addResource("hero", score));
    CHECK(MUST(registry.getResource<Score>("hero")) == score);
    CHECK_ERROR(registry.addResource("hero", player));
    CHECK_ERROR(registry.setResourcePath<Player>("missing", file));
    CHECK_ERROR(registry.setResourcePath<Player>("hero", {}));
    MUST(registry.setResourcePath<Player>("hero", file));
    MUST(registry.renameResource<Player>("hero", "player"));
    CHECK_ERROR(registry.getResource<Player>("hero"));
    CHECK(MUST(registry.getResource<Player>(hash_string("player"))) == player);
    player->heal();
    MUST(registry.saveAllResources());
    MUST(registry.removeResource<Player>("player"));
    CHECK_ERROR(registry.getResource<Player>("player"));
    CHECK(player->hp() == 76);

    auto restored = MUST(ResourceManager::loadResource<Player>(file));
    CHECK(restored->title() == "Alex" && restored->hp() == 76);
    restored->heal();
    MUST(ResourceManager::saveResource(*restored, file));
    CHECK(MUST(ResourceManager::loadResource<Player>(file))->hp() == 77);
    MUST(registry.addResource("saved", restored, file));
    restored->heal();
    MUST(registry.saveAllResources());
    CHECK(MUST(ResourceManager::loadResource<Player>(file))->hp() == 78);
    MUST(Alpha::Engine::writeDocumentFile(file, "broken"));
    CHECK_ERROR(ResourceManager::loadResource<Player>(file));
}
}

int main() {
    snapshots();
    roundTrip("registry-player.asav");
#if ALPHA_DOCUMENT_FORMATS
    roundTrip("registry-player.json");
    roundTrip("registry-player.cbor");
#endif
}
