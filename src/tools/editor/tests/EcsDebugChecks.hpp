#pragma once
#include "PlayDebug.hpp"
#include "EcsPanel.hpp"
#include <Alpha/Engine/SceneApplication.hpp>
#include <algorithm>

namespace Editor {
namespace ecs_check {
using namespace Alpha::Engine;
struct Sample {
    enum class Mode { Walking, Running };
    std::uint64_t target{9876543210ULL};
    bool visible{true};
    Mode mode{Mode::Running};
    std::string label{"spawned"};
};
struct Scenes {
    unsigned generation{1}, steps{}, starts{};
    unsigned revision() const { return generation; }
    Status start(Runtime&) { return {}; }
    Status update(Runtime&, float) { ++steps; return {}; }
    Status draw(Runtime&) { return {}; }
};
struct Input {
    int read(Runtime&) { return 0; }
};
struct Setup {
    static constexpr auto phase = Game::Phase::Input;
    Status start(Runtime&, Scenes& scenes) { ++scenes.starts; return {}; }
};
struct Motion {
    static constexpr auto phase = Game::Phase::Physics;
    struct Resource { unsigned updates{}, draws{}; };
    Status update(Runtime&, Scenes&, float, const int&, Resource& value) { ++value.updates; return {}; }
    Status draw(Runtime&, Scenes&, Resource& value) { ++value.draws; return {}; }
};
struct Settings {
    using Hud = UI::EmptyHud;
};
using Application = Game::SceneApplication<Scenes, Input, Settings, Motion, Setup>;
struct Adapter {
    static auto& debugGame(void* data) { return *static_cast<Application*>(data); }
};
}

inline Alpha::Engine::Status checkEcsDebug() {
    using namespace Alpha::Engine;
    using Debug = Authoring::EcsDebug;
    auto runtime = Runtime::create(Config{.workers = 1, .headless = true});
    if (!runtime) return fail(runtime.error());
    auto owner = runtime->createPersistentObject("Owner");
    auto spawned = runtime->createObject("Editor");
    if (!owner || !spawned) return fail("ECS debug objects");
    auto* item = *spawned;
    const auto id = item->id();
    item->setActive(false);
    item->transform().position.x = 42;
    auto sample = item->addComponent<ecs_check::Sample>();
    if (!sample) return fail(sample.error());
    std::vector<Debug::Entity> entities;
    Debug::entities(*runtime, entities);
    if (entities.size() != 2 || entities[1].id != id || entities[1].active || entities[1].count != 2 ||
        Debug::object(*runtime, id) != item) return fail("ECS debug omitted inactive or persistent objects");
    Debug::entities(*runtime, entities, [&](auto key) { return key != (*owner)->id(); });
    if (entities.size() != 1 || entities.front().name != "Editor") return fail("ECS debug filter");
    std::vector<Debug::Component> components;
    Debug::components(*runtime, id, components);
    auto has = [&](unsigned index, std::string_view key, std::string_view value) {
        return std::ranges::any_of(components[index].fields, [&](const Debug::Field& field) {
            return field.name == key && field.value == value;
        });
    };
    if (components.size() != 2 || components[0].name != "Transform" || !has(0, "position", "42, 0, 0"))
        return fail("ECS debug transform");
#if ALPHA_HAS_STATIC_REFLECTION && ALPHA_DOCUMENT_FORMATS
    if (components[1].name != "Sample" || !has(1, "target", "9876543210") ||
        !has(1, "mode", "1") || !has(1, "visible", "true") || !has(1, "label", "\"spawned\""))
        return fail("ECS debug reflected fields");
    (*sample)->visible = false;
    Debug::components(*runtime, id, components);
    if (!has(1, "visible", "false")) return fail("ECS debug stale field");
#endif
    if (auto status = runtime->destroyObject(id); !status) return status;
    Debug::components(*runtime, id, components);
    if (!components.empty() || Debug::object(*runtime, id)) return fail("ECS debug destroyed object");

    ecs_check::Application game;
    using Bridge = PlayDebug<ecs_check::Adapter>;
    using Resource = ecs_check::Motion::Resource;
    std::vector<Debug::System> systems;
    Bridge::systems(&game, systems);
    if (systems.size() != 3 || systems[0].name != "Setup" || systems[0].toggleable ||
        systems[1].name != "SceneStep" || systems[2].name != "Motion" || systems[2].phase != "Physics" ||
        Bridge::enableSystem(&game, 0, false) || Bridge::enableSystem(&game, 3, false) ||
        game.debugSystems().debugResource<Resource>()) return fail("ECS system order, phase or invalid toggle");
    if (auto status = game.start(*runtime); !status) return status;
    auto* resource = game.debugSystems().debugResource<Resource>();
    if (!resource || game.debugSystems().debugResource<ecs_check::Sample>()) return fail("ECS system resources");
    if (!Bridge::enableSystem(&game, 2, false)) return fail("ECS system disable");
    Bridge::systems(&game, systems);
    if (systems[2].enabled || !game.frame(*runtime, 0.01f) || !game.paint(*runtime) ||
        resource->updates || resource->draws || game.scenes.steps != 1)
        return fail("Disabled system ran or prevented another system");
    ++game.scenes.generation;
    if (!game.paint(*runtime) || game.scenes.starts != 2) return fail("ECS scene activation");
    resource = game.debugSystems().debugResource<Resource>();
    if (!resource || resource->draws || !Bridge::enableSystem(&game, 2, true) ||
        !game.frame(*runtime, 0.01f) || resource->updates != 1 || !game.paint(*runtime) || !resource->draws)
        return fail("ECS system toggle across scene transitions");
    struct Session {
        ecs_check::Application& game;
        bool paused{};
        bool playing() const { return true; }
        void systems(std::vector<Debug::System>& out) { Bridge::systems(&game, out); }
        bool enableSystem(unsigned index, bool enabled) { return Bridge::enableSystem(&game, index, enabled); }
    } play{game};
    EcsPanel panel;
    Surface ui(*runtime);
    PlayApi api{};
    api.describe = [](std::vector<ComponentSource>& out) {
        auto& source = out.emplace_back();
        source.value.type = "Sample";
        source.value.fields.push_back({"visible", 1});
        source.choices = {{"visible", "Off", 0}, {"visible", "On", 1}};
    };
    api.assign = [](GameObject* object, const PlayApi::Component& type, const Levels::Property& property) {
        auto* sample = object->getComponent<ecs_check::Sample>();
        if (!sample || type.type != "Sample" || property.name != "visible") return false;
        sample->visible = property.value == 1;
        return true;
    };
    auto display = [&](bool schedule, int x = 0, int y = 0) {
        ui.begin(nullptr);
        ui.mouse.inside = true;
        ui.mouse.pressed = x > 0;
        ui.mouse.x = float(x);
        ui.mouse.y = float(y);
        if (ui.mouse.pressed) panel.blur();
        panel.draw(ui, {0, 0, 200, 21}, {0, 25, 720, 106}, nullptr, *runtime, play, schedule, &api);
    };
    display(false, 20, 9);
    if (!panel.typing() || panel.selected() != (*owner)->id()) return fail("ECS panel selection");
    panel.events({{{}, "sample"}}, nullptr);
    display(false);
    if (panel.selected()) return fail("ECS component filter");
    auto added = runtime->createObject("Editor");
    if (!added || !(*added)->addComponent<ecs_check::Sample>()) return fail("ECS dynamic object");
    display(false);
    if (panel.selected() != (*added)->id()) return fail("ECS component filter missed a new entity");
    display(true, 660, 95);
    Bridge::systems(&game, systems);
    if (panel.typing() || systems[2].enabled) return fail("ECS panel system toggle");
    panel.reset();
    display(false, 20, 9);
    panel.events({{{}, "editor"}}, nullptr);
    display(false);
    if (panel.selected() != (*added)->id()) return fail("ECS panel included editor controls");
    auto enter = [&](std::string text, Key key = Key::Enter) {
        TextInput::Input event{};
        event.key.scancode = key;
        panel.events({{{}, std::move(text)}, event}, nullptr);
        display(false);
    };
    display(false, 395, 35);
    if (!play.paused || (*added)->active()) return fail("ECS activity toggle missed a spawned object");
    display(false, 395, 35);
    if (!(*added)->active()) return fail("ECS could not reactivate a spawned object");
    play.paused = false;
    display(false, 600, 53);
    if (!play.paused || !panel.typing()) return fail("ECS edit did not pause");
    enter("1, 2, nan");
    if (!panel.typing() || (*added)->transform().position.x != 0) return fail("ECS vector partial update");
    enter("2, -4, 0.25");
    auto p = (*added)->transform().position;
    if (panel.typing() || p.x != 2 || p.y != -4 || p.z != .25f) return fail("ECS position edit");
    display(false, 600, 73);
    enter("1, 2, 3", Key::Escape);
    if (panel.typing() || (*added)->transform().rotation.x) return fail("ECS Escape changed the object");
#if ALPHA_HAS_STATIC_REFLECTION && ALPHA_DOCUMENT_FORMATS
    display(false, 260, 73);
    Debug::components(*runtime, (*added)->id(), components);
    const auto& fields = components[1].fields;
    auto visible = std::ranges::find_if(fields, [](const auto& field) { return field.name == "visible"; });
    if (visible == fields.end()) return fail("ECS bool field missing");
    display(false, 600, 53 + int(visible - fields.begin()) * 20);
    enter("2");
    if (!panel.typing() || !(*added)->getComponent<ecs_check::Sample>()->visible)
        return fail("ECS accepted an invalid choice");
    enter("false");
    if (panel.typing() || (*added)->getComponent<ecs_check::Sample>()->visible)
        return fail("ECS registered field update");
    display(false, 260, 53);
#endif
    display(false, 600, 53);
    if (!panel.typing()) return fail("ECS edit focus");
    if (auto status = runtime->destroyObject((*added)->id()); !status) return status;
    auto replacement = runtime->createObject("Editor");
    if (!replacement) return fail(replacement.error());
    enter("8, 9, 10");
    if (panel.typing() || (*replacement)->transform().position.x)
        return fail("ECS stale draft applied to another object");
    if (auto result = ui.finish(); !result) return result;
    return {};
}
}
