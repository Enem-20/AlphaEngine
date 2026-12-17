#include "Check.hpp"
#include <Alpha/Engine/Runtime.hpp>
#include <vector>

using namespace Alpha::Engine;

struct ScheduleCamera {
    static constexpr auto type = "stable-camera";
    int position{};
};

void mixed(char** argv) {
    const std::filesystem::path root = "schedule-assets";
    std::error_code error;
    std::filesystem::create_directories(root, error);
    CHECK(!error);
    MUST(writeDocumentFile(root / "tick.lua", R"(
        local shared = Engine.shared()
        local calls = 0
        function Update()
            calls = calls + 1
            self.setPosition(calls, assert(shared.add("ordered", 1)), self.id)
        end
    )"));
    auto runtime = MUST(Runtime::create({.workers = 4, .assetRoot = root, .headless = true}));
    for (int i : {1, 2, 3}) MUST(runtime.loadModule(argv[i]));
    std::vector<GameObject*> units;
    for (unsigned i = 0; i < 128; ++i) {
        auto* object = MUST(runtime.createObject("mixed"));
        if (i < 32) MUST(object->addBehaviour("Move"));
        MUST(object->addBehaviour("Lua", "tick.lua"));
        units.push_back(object);
    }
    for (int frame = 1; frame <= 4; ++frame) {
        MUST(runtime.tick(.02f));
        CHECK(runtime.jobs().lastDispatch().participants == 1);
        CHECK(MUST(runtime.shared().add("ordered", 0)) == 160 * frame);
        for (auto* unit : units) {
            const auto& p = unit->transform().position;
            CHECK(p.x == frame && p.z == float(unit->id()));
        }
    }
    MUST(runtime.unloadModule("SchedulePlugin"));
    MUST(runtime.tick(.02f));
    CHECK(runtime.jobs().lastDispatch().participants > 1);
}

int main(int argc, char** argv) {
    CHECK(argc == 2 || argc == 4);
    if (argc == 4) mixed(argv);
    auto runtime = MUST(Runtime::create({.workers = 4, .headless = true}));
    MUST(runtime.loadModule(argv[1]));
    auto make = [&](const char* behaviour) {
        auto* object = MUST(runtime.createObject(behaviour));
        MUST(object->addBehaviour(behaviour));
        return object;
    };
    auto width = [&] {
        MUST(runtime.tick(.02f));
        return runtime.jobs().lastDispatch().participants;
    };
    make("Observer");
    make("Observer");
#if ALPHA_HAS_STATIC_REFLECTION
    CHECK(width() == 2);
    auto* owner = MUST(runtime.createObject("owner"));
    MUST(owner->addComponent<ScheduleCamera>());
    CHECK(width() == 1);
    MUST(owner->removeComponent<ScheduleCamera>());
    CHECK(width() == 3);
    MUST(runtime.destroyObject(owner->id()));
#else
    CHECK(width() == 1);
#endif
    std::vector<GameObject*> movers;
    for (int i = 0; i < 96; ++i) movers.push_back(make("Move"));
    auto shared = runtime.shared();
    for (int frame = 0; frame < 12; ++frame) {
        const auto before = MUST(shared.add("ordered", 0));
        CHECK(width() == 1);
        for (std::size_t i = 0; i < movers.size(); ++i)
            CHECK(movers[i]->transform().position.y == float(before + i + 1));
    }
    make("Sun");
#if ALPHA_HAS_STATIC_REFLECTION
    CHECK(width() == 2);
#endif
    auto* bridge = make("Link");
    CHECK(width() == 1);
    MUST(runtime.destroyObject(bridge->id()));
    MUST(runtime.loadModule(argv[1]));
#if ALPHA_HAS_STATIC_REFLECTION
    CHECK(width() == 2);
#else
    CHECK(width() == 1);
#endif
    MUST(runtime.unloadModule("SchedulePlugin"));
    CHECK(width() > 1);
}
