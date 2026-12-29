#include "Check.hpp"
#include <Alpha/Engine/Runtime.hpp>
#include <Alpha/Engine/WorldObjects.hpp>
#include <filesystem>

using namespace Alpha::Engine;

namespace {
struct Residents {
    GameObject::Handle actor{}, script{};
    bool changed{};
    GameObject* object(Runtime& r, unsigned) { return r.findObject(actor); }
    Status spawnWorld(Runtime& r, unsigned, bool defaults) {
        auto* npc = MUST(r.createObject("Guard"));
        actor = npc->id();
        if (defaults) {
            if (changed) npc->transform().position.x = 7;
            script = MUST(npc->addBehaviour("Lua", "npc.lua"));
        }
        return {};
    }
    Status releaseWorld(Runtime& r, unsigned) {
        if (actor) MUST(r.destroyObject(actor));
        actor = {};
        return {};
    }
    void restoredWorld(Runtime&, unsigned) {}
};
}

int main(int argc, char** argv) {
#if ALPHA_PACKED_GAME
    (void)argc;
    auto game = MUST(Runtime::create({.workers = 1, .headless = true}, argv[0]));
#else
    CHECK(argc == 3);
    auto root = std::filesystem::path(__FILE__).parent_path() / "game_api/scene_lua";
    auto game = MUST(Runtime::create({.workers = 1, .assetRoot = root, .headless = true}));
    MUST(game.loadModule(argv[1]));
    MUST(game.loadModule(argv[2]));
#endif
    Residents scene;
    detail::WorldObjects journal;
    journal.clear(8192);
    const unsigned order[]{0};
    auto slots = std::span(order);
    auto enter = [&] { return journal.enter(0, game, scene, slots); };
    auto leave = [&] { return journal.retire(0, game, scene, slots); };
    auto tick = [&](float ticks, float wakes) {
        MUST(game.tick(.1f));
        auto p = scene.object(game, 0)->transform().position;
        CHECK(p.x == ticks && p.y == 1 && p.z == wakes);
    };
    MUST(enter());
    MUST(leave());
    CHECK(!journal.usage().saved);
    MUST(enter());
    tick(1, 1);
    auto old = scene.script;
    auto actor = scene.actor;
    MUST(leave());
    CHECK(!game.findObject(actor) && journal.usage().saved);
    MUST(game.tick(.1f));
    scene.changed = true;
    CHECK_ERROR(enter());
    CHECK(!scene.actor && journal.usage().saved);
    scene.changed = false;
    for (unsigned i = 2; i <= 12; ++i) {
        MUST(enter());
        CHECK(!game.findObject(actor));
        CHECK_ERROR(scene.object(game, 0)->setEnabled(old, false));
        tick(float(i), float(i));
        MUST(leave());
    }
    // Dormant saves have no live VM or transient handles.
    unsigned char data[4096]{};
    FixedWriter out(data, sizeof(data), 1);
    MUST(journal.write(out, game, scene, [&](unsigned) { return slots; }, [](unsigned) { return false; }));
    FixedReader in(data, MUST(out.finish()), 1);
    journal.clear(8192);
    struct Layout { unsigned regions[1]{}, offsets[2]{0, 1}; };
    struct Map { std::span<const unsigned> regions, offsets; };
    Layout layout;
    MUST(journal.read(in, Map{layout.regions, layout.offsets}));
    MUST(in.finish());
    MUST(enter());
    tick(13, 13);
    MUST(leave());

    journal.clear(8192);
    MUST(enter());
    MUST(scene.object(game, 0)->setEnabled(scene.script, false));
    MUST(leave());
    MUST(enter());
    MUST(game.tick(.1f));
    CHECK(scene.object(game, 0)->transform().position.x == 0);
    MUST(leave());
}
