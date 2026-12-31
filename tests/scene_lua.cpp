#include <Alpha/Engine/detail/SceneBehaviours.hpp>
#include <Alpha/Engine/UI.hpp>

using namespace Alpha::Engine;

namespace {
struct Pilot {
    unsigned ticks{};
    bool flying{};
};
detail::SceneObjects objects;
detail::SceneBehaviours scripts;
}

int main() {
    if (GameScripts::count) {
        const auto utf8 = GameScripts::lookup("utf8 text.lua");
        const auto empty = GameScripts::lookup("empty.lua");
        if (!utf8.source || std::strcmp(utf8.source, "return \"Привет\"")) return 30;
        if (!empty.source || *empty.source) return 31;
    }
    objects.attach(scripts.host());
    auto made = objects.createObject("Ship");
    if (!made || !(*made)->addComponent(Pilot{})) return 1;
    auto* ship = *made;
    const auto id = ship->id();
    if (ship->addBehaviour("Lua", "missing.lua") || ship->addBehaviour("Unknown", "turn.lua")) return 2;
    auto motion = ship->addBehaviour("Lua", "motion.lua");
    if (!GameLua::available()) return motion ? 3 : 0;
    auto turn = ship->addBehaviour("Lua", "turn.lua");
    if (!motion || !turn || *turn == *motion || ship->transform().position.y != 0) return 4;
    if (!GameLimits::dynamic && GameLimits::luaInstances == 2 && ship->addBehaviour("Lua", "turn.lua")) return 5;
    if (!ship->setEnabled(*motion, false) || !scripts.tick(1, objects) || ship->transform().position.y != 0) return 6;
    if (!ship->setEnabled(*motion, true) || !scripts.tick(1, objects) ||
        ship->transform().position.y != 111 || ship->transform().position.x != 1 ||
        ship->transform().rotation.x != 2) return 7;
#if ALPHA_HAS_STATIC_REFLECTION
    auto* pilot = ship->getComponent<Pilot>();
    if (!pilot || pilot->ticks != 1 || !pilot->flying) return 8;
#endif
    ship->setActive(false);
    if (!scripts.tick(1, objects) || !scripts.tick(1, objects) || ship->transform().position.y != 1111) return 9;
    ship->setActive(true);
    if (!scripts.tick(.5f, objects) || ship->transform().position.y != 1121 ||
        ship->transform().position.x != 1.5f || ship->transform().rotation.x != 2.5f) return 10;

    unsigned char data[1024]{};
    GameWriter out(data, sizeof(data), 1);
    if (!objects.write(out) || !scripts.write(out) || !out.write(42u)) return 11;
    auto size = out.finish();
    if (!size || *size > 512) return 12;
    GameReader in(data, *size, 1);
    auto check = in;
    unsigned end{};
    detail::SceneOwners owners, empty;
    if (!objects.verify(check, &owners)) return 13;
    auto bad = check;
    if (scripts.verify(bad, &empty) || !scripts.verify(check, &owners) ||
        !check.read(end) || end != 42 || !check.finish()) return 13;

    if (!scripts.tick(1, objects) || !ship->removeBehaviour(*turn) || ship->removeBehaviour(*turn) ||
        ship->transform().rotation.y != 1 || !scripts.close() || ship->transform().position.y != 12121) return 14;
    if (!objects.read(in) || !scripts.read(in, objects) || !in.read(end) || !in.finish()) return 15;
    ship = objects.findObject(id);
    if (!ship || !scripts.tick(1, objects) || ship->transform().position.y != 1121 ||
        ship->transform().position.x != 2.5f || ship->transform().rotation.x != 3.5f) return 16;
    if (!ship->setEnabled(*motion, false) || !scripts.tick(.5f, objects) ||
        ship->transform().position.y != 2121 || ship->transform().position.x != 2.5f ||
        ship->transform().rotation.x != 4) return 17;
    if (!objects.destroyObject(id) || !scripts.tick(1, objects)) return 18;
    auto other = objects.createObject("Second");
    if (!other || !(*other)->addBehaviour("Lua", "turn.lua") || !scripts.tick(1, objects) ||
        (*other)->transform().rotation.x != 1) return 19;
#if ALPHA_HAS_STATIC_REFLECTION
    if (!(*other)->addComponent(UI::Text{.text="initial"}) || !(*other)->addComponent(Material{}) ||
        !(*other)->addBehaviour("Lua", "fields.lua") || !scripts.tick(1, objects)) return 28;
    const auto* label = (*other)->getComponent<UI::Text>();
    const auto* wall = (*other)->getComponent<Material>();
    if (!label || label->text != "60 FPS" || !wall || wall->shader != "shaders/receiver.slang" ||
        wall->blend != "opaque" || wall->parameters.size() != 2 || wall->parameters[0].numbers[1] != 3.4f ||
        wall->parameters[1].numbers[0] != .002f) return 29;
#endif
#if !ALPHA_PS1
    if constexpr (GameLimits::dynamic) {
        auto jobs = Jobs::create(4);
        if (!jobs) return 21;
        jobs->setAdaptive(false);
        detail::SceneObject* actors[32]{};
        for (auto& actor : actors) {
            auto created = objects.createObject("Actor");
            if (!created || !(*created)->addBehaviour("Lua", "turn.lua")) return 22;
            actor = *created;
        }
        unsigned first{};
        for (auto* actor : actors) {
            auto handle = actor->addBehaviour("Lua", "order.lua");
            if (!handle) return 23;
            if (!first) first = *handle;
        }
        if (!scripts.tick(1, objects, *jobs) || !scripts.tick(1, objects, *jobs)) return 24;
        if (jobs->workerCount() > 1 && jobs->lastDispatch().participants < 2) return 24;
        for (auto* actor : actors) if (actor->transform().rotation.x != 6) return 25;
        if (!actors[0]->removeBehaviour(first) || !scripts.tick(1, objects, *jobs)) return 26;
        for (auto* actor : actors)
            if (actor->transform().rotation.x != (actor == actors[0] ? 7 : 14)) return 27;
    }
#endif
    return scripts.close() ? 0 : 20;
}
