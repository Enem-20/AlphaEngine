#include "Check.hpp"
#include <Alpha/Engine/Runtime.hpp>
#include <Alpha/Contracts/Rectangle.hpp>
#include <fstream>

using namespace Alpha::Engine;
namespace fs = std::filesystem;

struct Health {
    static constexpr auto type = "Game.Health.v1";
    int value;
    std::uint64_t target;
};

struct WrongHealth {
    static constexpr auto type = Health::type;
    float different;
    std::uint64_t id;
};

struct Progress {
    std::string level;
    std::vector<std::string> inventory;
};

namespace Inventory {
struct Progress { int type{}; };
}

static_assert(std::string_view(componentType<const Progress&>) == "Progress");
static_assert(std::string_view(componentType<Inventory::Progress>) == "Inventory::Progress");
static_assert(std::string_view(componentType<Health>) == "Game.Health.v1");

int main(int argc, char** argv) {
    CHECK(argc == 3);
    std::error_code error;
    const auto root = fs::current_path(error) / "scene-save";
    CHECK(!error);
    const auto path = root / "level.asav";
    const auto slot = root / "campaign.asav";
    const Config config{.workers = 4, .headless = true};
    std::uint64_t playerId, targetId, handle, next;
    std::string memory;
    {
        auto game = MUST(Runtime::create(config));
        MUST(game.loadModule(argv[1]));
        auto& player = *MUST(game.createObject("Player"));
        playerId = player.id();
        handle = MUST(player.addBehaviour("Walker", "left"));
        auto& target = *MUST(game.createObject("目标"));
        targetId = target.id();
        target.setActive(false);
        target.transform().scale = {1, 2, 3};
        target.transform().rotation.y = -7;
        MUST(target.addComponent(Rectangle{3, 5, 107, 111, 121, 61}));
        MUST(target.addComponent(Health{5, playerId}));
        CHECK_ERROR(player.addComponent(WrongHealth{2.f, playerId}));
        MUST(target.addComponent(Progress{"Пещера", {"apple", "cake", std::string(256, '#')}}));
        MUST(player.addComponent(Health{78, targetId}));
        for (int i = 0; i < 500; ++i)
            MUST(MUST(game.createObject("Unit"))->addComponent(Health{i, playerId}));
        const auto removed = MUST(game.createObject("removed"))->id();
        MUST(game.destroyObject(removed));
        next = removed + 1;
        MUST(game.tick(1));
        MUST(game.tick(1));
        CHECK(player.transform().position.x == 2);
        MUST(game.loadModule(argv[2]));
        MUST(game.tick(1));
        CHECK(player.transform().position.x == 3 && player.transform().position.y == 1);
        CHECK(player.transform().position.z == 2);

        memory = MUST(game.serializeGame());
        CHECK(memory == MUST(game.serializeGame()));
        auto pending = game.saveGameAsync(path);
        player.getComponent<Health>()->value = -1;
        MUST(game.tick(1));
        MUST(pending.get());
        CHECK(MUST(readSaveFile(path)) == memory);
        CHECK(player.setEnabled(handle, false));
        MUST(game.tick(1));
        Progress campaign{"First", {"key", "torch"}};
        auto write = game.saveGameAsync(slot, campaign);
        campaign.inventory.clear();
        MUST(write.get());
        CHECK_ERROR(game.jobs().submit([&] { return game.serializeGame(); }).get());
        CHECK_ERROR(game.jobs().submit([&] { return game.deserializeGame(memory); }).get());
    }

    auto game = MUST(Runtime::create(config));
    auto& original = *MUST(game.createObject("existing"));
    const auto originalId = original.id();
    auto conflict = game.loadGame(path);
    CHECK(!conflict && conflict.error().contains("Conflicting component type: Game.Health.v1"));
    MUST(game.registerComponents<Health>());
    CHECK(game.mayHaveComponent<const Transform>() && game.mayHaveComponent<GameObject>());
    CHECK(!game.mayHaveComponent<Health>());
    CHECK_ERROR(game.loadGame(path));
    MUST(game.loadModule(argv[1]));
    CHECK_ERROR(game.deserializeGame(memory.substr(0, memory.size() - 1)));
    auto bad = memory;
    const auto stateType = bad.find("Test.Journey.v1");
    CHECK(stateType != std::string::npos);
    bad[stateType] = '!';
    CHECK_ERROR(game.deserializeGame(bad));
    CHECK(game.findObject(originalId) == &original);

    MUST(game.loadGame(path));
    CHECK(game.mayHaveComponent<const Health>());
    auto* player = game.findObject(playerId);
    CHECK(player && player->name() == "Player");
    CHECK(player->getComponent<Health>()->value == 78);
    auto* target = game.findObject(player->getComponent<Health>()->target);
    CHECK(target && target->id() == targetId && target->name() == "目标");
    CHECK(target->getComponent<Health>()->target == playerId);
    const auto* loot = target->getComponent<Progress>();
    CHECK(loot && loot->level == "Пещера" && loot->inventory[2] == std::string(256, '#'));
    CHECK(!target->active() && target->transform().scale.z == 3 && target->transform().rotation.y == -7);
    CHECK(target->getComponent<Rectangle>()->a == 61);
    CHECK(MUST(game.serializeGame()) == memory);
    CHECK(MUST(game.createObject("new"))->id() == next);
    MUST(game.tick(1));
    CHECK(player->transform().position.x == 4 && player->transform().position.y == 1);
    CHECK(player->transform().position.z == 1);

    Progress progress{"Unchanged", {}};
    CHECK_ERROR(game.loadGame(path, progress));
    CHECK_ERROR(game.loadGame(slot));
    std::vector<int> wrong{42};
    CHECK_ERROR(game.loadGame(slot, wrong));
    CHECK(wrong.size() == 1 && wrong.front() == 42);
    CHECK(progress.level == "Unchanged" && game.findObject(playerId) == player);
    MUST(game.loadGame(slot, progress));
    CHECK(progress.level == "First" && progress.inventory[1] == "torch");
    player = game.findObject(playerId);
    MUST(game.tick(1));
    CHECK(player->transform().position.x == 4);
    CHECK(player->setEnabled(handle, true));
    MUST(game.tick(1));
    CHECK(player->transform().position.x == 5 && player->transform().position.y == 1);

    std::ofstream(path, std::ios::binary | std::ios::trunc) << "damaged";
    CHECK_ERROR(game.loadGame(path));
    CHECK(game.findObject(playerId) == player);
    CHECK(game.unloadModule("CounterModule"));
    CHECK_ERROR(game.saveGame(slot));
    CHECK_ERROR(game.saveGameAsync(slot).get());
    CHECK_ERROR(game.saveGameAsync(slot, progress).get());
    MUST(game.loadModule(argv[1]));
    MUST(game.loadGame(slot, progress));
    CHECK(game.findObject(playerId)->transform().position.x == 4);
    auto empty = MUST(Runtime::create(config));
    MUST(game.deserializeGame(MUST(empty.serializeGame())));
    CHECK(!game.findObject(playerId));
}
