#include "../Check.hpp"
#include <Alpha/Engine/Game.hpp>
#include <Alpha/Engine/SceneApplication.hpp>
#include <LevelControls.hpp>
#include "features.hpp"
#include <Alpha/Engine/LuaUI.hpp>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <thread>

using namespace Alpha::Engine;

namespace scene_systems {
struct Input {
    struct Command { int delta; };
    Command read(Runtime&) { return {3}; }
};

struct Scenes {
    std::string calls;
    unsigned generation{};
    bool reload{}, reject{};
    unsigned revision() const { return generation; }
    Status start(Runtime&) { ++generation; return {}; }
    Status updateSystems(Runtime&, float) { calls += "systems "; return {}; }
    Status update(Runtime&, float) { calls += "default "; return {}; }
    Status draw(Runtime&) { calls += "scene "; return {}; }
};

struct Position { int x{}; };
struct Target { int x{}; };

struct Motion {
    using Resource = Position;
    inline static unsigned live{};
    Motion() { ++live; }
    Motion(const Motion&) = delete;
    ~Motion() { --live; }
    Status start(Runtime&, Scenes& scenes, Position& position) {
        CHECK(position.x == 0 && live == 1);
        scenes.calls += "spawn ";
        return {};
    }
    Status update(Runtime& game, Scenes& scenes, float, const Input::Command& command, Position& position) {
        scenes.calls += "move ";
        position.x += command.delta;
        if (std::exchange(scenes.reload, false)) return scenes.start(game);
        return {};
    }
};

struct Camera {
    using Resource = Target;
    static constexpr auto phase = Game::Phase::Camera;
    Status start(Runtime&, Scenes& scenes, const Position& motion, Target& target) {
        CHECK(target.x == 0 && motion.x == 0);
        scenes.calls += "camera ";
        if (scenes.reject) return fail("Camera unavailable");
        return {};
    }
    Status update(Runtime&, Scenes& scenes, float, const Input::Command& command, const Position& motion, Target& target) {
        CHECK(motion.x == target.x + command.delta);
        target.x = motion.x;
        scenes.calls += "follow ";
        return {};
    }
    Status draw(Runtime&, Scenes& scenes, const Position& motion, Target& target) {
        CHECK(motion.x == target.x);
        scenes.calls += "view ";
        return {};
    }
};

struct Overlay {
    static constexpr int order = -30;
    static constexpr auto phase = Game::between<Game::Phase::Camera, Game::Phase::Rendering>();
    Status draw(Runtime&, Scenes& scenes, const Target& camera, const Position& motion) {
        CHECK(camera.x == motion.x);
        scenes.calls += "overlay ";
        return {};
    }
};

struct Invalid {
    Status start(Runtime&, Scenes&);
    void update(Runtime&, Scenes&, float, const Input::Command&);
};
struct Early {
    static constexpr int order = -1;
    Status start(Runtime&, Scenes&) { return {}; }
};
struct Late {
    static constexpr auto phase = Game::Phase::Rendering;
    static constexpr int order = -100;
    Status start(Runtime&, Scenes&) { return {}; }
};
using Sorted = Game::SystemRegistry<Late, Overlay, Camera, Motion, Early>;
static_assert(std::same_as<Sorted::Pipeline, Game::SystemPipeline<Early, Motion, Camera, Overlay, Late>>);
struct Duplicate {
    using Resource = Target;
    Status draw(Runtime&, Scenes&) { return {}; }
};
struct Copy {
    Status start(Runtime&, Scenes&, Position) { return {}; }
};
struct Empty {};
struct CustomPhase {
    static Status updateScene(Runtime& game, Scenes& scenes, float dt) {
        return scenes.updateSystems(game, dt);
    }
};
template<class... Systems>
concept Registered = requires { typename Game::SceneApplication<Scenes, Input, Empty, Systems...>; };
static_assert(Game::SceneSystem<Motion, Scenes, Input>);
static_assert(std::same_as<Game::SystemRegistry<Copy, Motion>::Pipeline, Game::SystemPipeline<Copy, Motion>>);
static_assert(Registered<Motion, Camera, Overlay>);
static_assert(!Registered<Camera> && !Registered<Motion, Motion>);
static_assert(!Registered<Motion, Camera, Duplicate> && !Registered<Motion, Copy>);
static_assert(!Registered<Invalid> && !Registered<Empty>);

void lifecycle(Runtime& game) {
    using Registry = Game::SystemRegistry<Overlay, Camera, Motion>;
    static_assert(std::same_as<Registry::Pipeline, Game::SystemPipeline<Motion, Camera, Overlay>>);
    Game::RegisteredApplication<Scenes, Input, Empty, Registry> app;
    auto& scenes = app.scenes;
    MUST(app.start(game));
    MUST(app.frame(game, .01f));
    CHECK(std::exchange(scenes.calls, {}) == "spawn camera default move follow scene view overlay ");
    scenes.reload = true;
    MUST(app.frame(game, .01f));
    CHECK(std::exchange(scenes.calls, {}) == "default move spawn camera scene view overlay ");
    MUST(scenes.start(game));
    scenes.reject = true;
    auto result = app.frame(game, .01f);
    CHECK(!result && result.error() == "Camera unavailable");
    CHECK(scenes.calls == "spawn camera " && Motion::live == 0);
}

void defaults(Runtime& game) {
    Game::SceneApplication<Scenes, Input, Empty> app;
    MUST(app.start(game));
    MUST(app.frame(game, .01f));
    CHECK(app.scenes.calls == "default scene ");
    Game::SceneApplication<Scenes, Input, CustomPhase, Motion> custom;
    MUST(custom.start(game));
    MUST(custom.frame(game, .01f));
    CHECK(custom.scenes.calls == "spawn systems move scene ");
}
}

namespace {
struct SelectionObject {
    bool included = true;
    int value{};
    bool active() const { return true; }

    template<class T>
    T* getComponent() { return included ? &value : nullptr; }
};

struct SelectionRuntime {
    unsigned membership{};
    Result<unsigned> membershipRevision() const { return membership; }
};

struct SelectionScene {
    mutable SelectionObject objects[64];
    unsigned size = 64;
    unsigned objectCount() const { return size; }
    unsigned revision() const { return 0; }
    SelectionObject* object(SelectionRuntime&, unsigned index) const { return &objects[index]; }
};

void selectionContracts() {
    SelectionScene scene, other;
    SelectionRuntime runtime;
    SceneSelection<64, ComponentMatch::All, int> selection;
    scene.size = 2;
    unsigned visited = 0;
    MUST(selection.each(scene, runtime, [&](unsigned index, SelectionObject&) {
        CHECK(index == 0);
        scene.objects[1].included = false;
        ++runtime.membership;
        ++visited;
    }));
    CHECK(visited == 1);
    for (auto& object : other.objects) object.included = false;
    scene.size = 64;
    scene.objects[1].included = true;
    ++runtime.membership;
    visited = 0;
    MUST(selection.each(scene, runtime, [&](unsigned index, SelectionObject&) -> Status {
        CHECK(index == visited++);
        if (index == 0)
            return selection.each(other, runtime, [](unsigned, SelectionObject&) { CHECK(false); });
        return {};
    }));
    CHECK(visited == 64);

    SceneSelection<42, ComponentMatch::All, int> bounded;
    scene.size = 42;
    visited = 0;
    MUST(bounded.each(scene, runtime, [&](unsigned, SelectionObject&) { ++visited; }));
    CHECK(visited == 42);
    scene.size = 43;
    CHECK_ERROR(bounded.each(scene, runtime, [](unsigned, SelectionObject&) { CHECK(false); }));
}
}

void levels(Runtime& game) {
    struct Overlay {
        Status draw(Runtime&, Gameplay::Scenes&) { return {}; }
    };
    Game::SceneApplication<Gameplay::Scenes, scene_systems::Input, scene_systems::Empty, Overlay> app;
    auto& scenes = app.scenes;
    auto count = [&] {
        unsigned total = 0;
        game.each<Rectangle>([&](Rectangle&) { ++total; });
        return total;
    };
    MUST(app.start(game));
    Alpha::Engine::Levels::View viewport{0, 0, 320, 240};
    CHECK(viewport.fit(640, 360) == .5f);
    CHECK(viewport.x == 0 && viewport.y == 30 && viewport.width == 320 && viewport.height == 180);
    CHECK(!std::strcmp(scenes.name(), "Harbor"));
    CHECK(count() == 4);
    const auto revision = scenes.revision();
    CHECK_ERROR(scenes.load(game, "Unknown"));
    CHECK(scenes.revision() == revision && count() == 4 && !std::strcmp(scenes.name(), "Harbor"));
    const auto previous = scenes.object(game, 0)->id();
    scenes.prepareWith([](const Gameplay::Scenes::Pending& pending, Gameplay::Scenes::BodyBudget&) -> Status {
        CHECK(pending.size() > 0 && pending.object(0));
        return fail("Preflight rejected scene");
    });
    CHECK_ERROR(scenes.load(game, "Beacon"));
    CHECK(scenes.loaded() && scenes.revision() == revision && count() == 4);
    CHECK(scenes.object(game, 0)->id() == previous);
    scenes.prepareWith(nullptr);
    MUST(scenes.load(game, "Harbor"));
    CHECK(scenes.revision() != revision && count() == 4);
    auto* dock = scenes.object(game, 0);
    CHECK(dock);
    using Spin = Gameplay::Components::Spin;
    using Velocity = Gameplay::Components::Velocity;
    Gameplay::Scenes::Selection<ComponentMatch::All, Spin, Velocity> both;
    Gameplay::Scenes::Selection<ComponentMatch::Any, Spin, Velocity> either;
    auto countSelection = [&](auto& selection) {
        unsigned selected = 0;
        MUST(selection.each(scenes, game, [&](unsigned, auto&) { ++selected; }));
        return selected;
    };
    CHECK(countSelection(both) == 0 && countSelection(either) == 0);
    MUST(dock->addComponent(Gameplay::Components::Velocity{8, 0, 0}));
    CHECK(countSelection(both) == 0 && countSelection(either) == 1);
    MUST(dock->addComponent(Gameplay::Components::Spin{0, 0, 40}));
    CHECK(countSelection(both) == 1 && countSelection(either) == 1);
    MUST(scenes.updateSystems(game, .25f));
    CHECK(dock->transform().position.x == 162 && dock->transform().rotation.z == 10);
    dock->setActive(false);
    CHECK(countSelection(either) == 0);
    MUST(scenes.updateSystems(game, .25f));
    dock->setActive(true);
    MUST(dock->removeComponent<Gameplay::Components::Velocity>());
    MUST(dock->removeComponent<Gameplay::Components::Spin>());
    CHECK(countSelection(both) == 0 && countSelection(either) == 0);
    MUST(dock->addComponent(Gameplay::Components::PlayerInput{2}));
    Gameplay::LevelControls input;
    auto controls = [](unsigned port) {
        return GameInput{static_cast<unsigned short>(port == 2 ? GameButton::Right : GameButton::Left)};
    };
    MUST(input.update(game, scenes, .1f, controls));
    CHECK(dock->transform().position.x == 172);
    MUST(dock->removeComponent<Gameplay::Components::PlayerInput>());
    MUST(input.update(game, scenes, .1f, controls));
    CHECK(dock->transform().position.x == 172);
    dock->transform().position.x = 162;
    MUST(scenes.updateSystems(game, .25f));
    CHECK(dock->transform().position.x == 162 && dock->transform().rotation.z == 10);
    game.each<Transform, Rectangle>([](Transform& t, const Rectangle& r) {
        if (r.width == 16)
            t.position = {275, 150};
    });
    auto* gate = scenes.object(game, 2)->getComponent<Gameplay::Components::SceneExit>();
    CHECK(gate);
    gate->enabled = false;
    MUST(app.frame(game, .01f));
    CHECK(!std::strcmp(scenes.name(), "Harbor"));
    gate->enabled = true;
    MUST(app.frame(game, .01f));
    CHECK(!std::strcmp(scenes.name(), "Harbor"));
    auto neutral = [](unsigned) { return GameInput{}; };
    MUST(input.update(game, scenes, .01f, neutral));
    CHECK(count() == 4 && !std::strcmp(scenes.name(), "Beacon"));
    auto select = [](unsigned) { return GameInput{0, static_cast<unsigned short>(GameButton::Select)}; };
    auto start = [](unsigned) { return GameInput{0, static_cast<unsigned short>(GameButton::Start)}; };
    MUST(input.update(game, scenes, .01f, select));
    CHECK(!std::strcmp(scenes.name(), "Harbor"));
    MUST(input.update(game, scenes, .01f, start));
    CHECK(!std::strcmp(scenes.name(), "Beacon"));
    for (int i = 0; i < 10; ++i)
        MUST(scenes.load(game, unsigned(i % 2)));
    CHECK(count() == 4);
    MUST(scenes.load(game, "Lookout"));
    CHECK(count() == 0);
    auto* camera = scenes.object(game, 0);
    CHECK(camera && camera->getComponent<Camera3D>()->verticalFov == 48);
    MUST(scenes.draw(game));
    CHECK(game.draw().frame().count > 0);
    MUST(game.tick(.01f));
    MUST(scenes.load(game, "Harbor"));
    CHECK(count() == 4);
    struct FailingStartup {
        Status start(Runtime&, Gameplay::Scenes&) { return fail("Startup failed"); }
    };
    Game::SystemPipeline<FailingStartup> systems;
    CHECK_ERROR(systems.sync(game, scenes));
    CHECK(!scenes.loaded() && count() == 0);
    MUST(scenes.load(game, "Harbor"));
    CHECK(scenes.loaded() && count() == 4);
}

void reload(Runtime& game) {
    const auto path = std::filesystem::path(ALPHA_LIVE_LUA_DIR) / "probe.lua";
    auto write = [&](const char* source) {
        std::ofstream file(path);
        file << source;
        file.close();
        CHECK(file.good());
    };
    write("local t=self:getComponent('Transform') local bar=self:getComponent('ProgressBar') "
          "state.n=0 function Update() state.n=state.n+1 t.position.z=state.n bar.value=state.n/4 end");
    auto* object = MUST(game.createObject("live"));
    MUST(object->addComponent(UI::RectTransform{.x = 10, .y = 10, .width = 100, .height = 8}));
    auto* bar = MUST(object->addComponent(UI::ProgressBar{}));
    const auto membership = game.membershipRevision();
    auto handle = MUST(object->addBehaviour("Lua", "probe.lua"));
    CHECK(game.membershipRevision() == membership);
    MUST(game.tick(.01f));
    CHECK(object->transform().position.z == 1 && bar->value == .25f);
    std::this_thread::sleep_for(std::chrono::milliseconds(280));
    write("function Update(");
    MUST(game.tick(.01f));
    CHECK(object->transform().position.z == 2 && bar->value == .5f);
    std::this_thread::sleep_for(std::chrono::milliseconds(280));
    write("local t=self:getComponent('Transform') state.n=0 function Update() state.n=state.n+10 "
          "t.position.z=state.n end");
    MUST(game.tick(.01f));
    CHECK(object->transform().position.z == 12);
    MUST(object->setEnabled(handle, false));
    MUST(game.tick(.01f));
    CHECK(object->transform().position.z == 12);
    MUST(object->removeBehaviour(handle));
    CHECK(game.membershipRevision() == membership);
    std::filesystem::remove(path);
}

#if ALPHA_PORTABLE_LUA && ALPHA_HAS_STATIC_REFLECTION
void screen(Runtime& game) {
    auto& canvas = game.ui();
    UI::LuaScreen panel(canvas);
    MUST(panel.setMaterial("materials/default.mat"));
    MUST(panel.open(R"(
        ui:mount(Canvas{
            Button{x=10,y=10,width=60,height=24},
            Icon{x=80,y=12,width=24,height=24,material="materials/icon.mat"}
        })
    )"));
    GameFrame preview;
    preview.begin();
    MUST(canvas.frame(320, 240, {}, preview));
    CHECK(preview.frame().count == 2);
    const auto* commands = preview.frame().commands;
    CHECK(commands[0].surface.material && commands[0].surface.material->source == "materials/default.mat");
    CHECK(commands[1].surface.material && commands[1].surface.material->source == "materials/icon.mat");
    MUST(panel.close());
    MUST(panel.setMaterial(""));
    MUST(panel.open(R"(
        local wrap = ui:state(false)
        ui:mount(Canvas{
            Label{width=22,height=22,text="AA AA",wrapText=ui:bind(wrap,function() return wrap:get() end)}
        })
        function Update() wrap:set(true) end
    )"));
    int firstRow = 240;
    auto capture = [&](int, int y, int, int, unsigned) {
        firstRow = std::min(firstRow, y);
        return true;
    };
    MUST(canvas.frame(320, 240, {}, capture));
    CHECK(firstRow == 6);
    MUST(panel.update(.01f));
    firstRow = 240;
    MUST(canvas.frame(320, 240, {}, capture));
    CHECK(firstRow == 0);
    MUST(panel.close());
    const auto word = UI::fixed::captionLine("AA BBB", 0, 6, 4);
    CHECK(word.end == 2 && word.next == 3 && word.columns == 2);
    const auto utf = UI::fixed::captionLine("абв", 0, 6, 2);
    CHECK(utf.end == 4 && utf.next == 4 && utf.columns == 2);

    MUST(panel.open(R"(
        local object = ui:createObject()
        local rect = object:addComponent("RectTransform")
        rect.x = 12
        rect.width = 100
        assert(ui:findObject(object.id):getComponent("RectTransform").x == 12)
        local label = object:addComponent("Label")
        label.text = "START"
        assert(label.text == "START")
        local button = object:addComponent("Button")
        assert(button.interactable and not button.clicked)
        local bar = object:addComponent("ProgressBar")
        function Update()
            bar.value = 0.5
            assert(object:getComponent("ProgressBar").value == 0.5)
        end
    )"));
    CHECK(canvas.size() == 1);
    MUST(panel.update(.01f));
    MUST(game.tick(.01f));
    MUST(panel.close());
    CHECK(canvas.size() == 0);
    MUST(panel.open(R"(
        local count = ui:state(0)
        local calls, frames = 0, 0
        ui:mount(Canvas{
            referenceWidth=320, referenceHeight=240,
            Button{x=12, y=15, text="Add", wrapText=true, onClick=function() count:set(count:get()+1) end},
            Label{x=12, y=60, text=ui:bind(count,function()
                calls = calls + 1
                return string.format("%d", count:get())
            end)}
        })
        function Update()
            assert(count:get() == (frames == 0 and 0 or 1))
            frames = frames+1
            assert(calls == count:get()+1)
            count:set(count:get())
        end
    )"));
    CHECK(canvas.size() == 3);
    MUST(panel.update(.01f));
    auto paint = [](int, int, int, int, unsigned) { return true; };
    MUST(canvas.frame(320, 240, UI::Navigation{.activate = true}, paint));
    MUST(panel.update(.01f));
    MUST(canvas.frame(320, 240, {}, paint));
    MUST(panel.update(.01f));
    MUST(panel.close());
    MUST(panel.open("local root=Canvas{} for i=1,16 do root[i]=ProgressBar{value=.5} end ui:mount(root)"));
    CHECK(canvas.size() == 17);
    MUST(panel.close());
    CHECK_ERROR(panel.open("ui:mount(Canvas{Label{colour=1}})"));
    CHECK_ERROR(panel.open(
        "local a=ui:state(1) ui:mount(Canvas{Label{x=ui:bind(a,function() a:set(2) return 1 end)}})"));
    CHECK_ERROR(panel.open("ui:createObject():addComponent('Button').clicked=true"));
    CHECK_ERROR(panel.open("ui:createObject():addComponent('Label').text='a\000b'"));
    CHECK_ERROR(panel.open("ui:createObject():addComponent('Unknown')"));
    CHECK_ERROR(panel.open(R"(
        local o = ui:createObject()
        local bar = o:addComponent("ProgressBar")
        assert(ui:destroyObject(o))
        assert(not ui:findObject(o.id))
        ui:createObject():addComponent("ProgressBar")
        bar.value = 0.4
    )"));
    CHECK(canvas.size() == 0);
}
#endif

int main(int, char** argv) {
    auto config = MUST(Game::configuration(argv[0]));
    config.headless = true;
    config.silent = true;
    auto runtime = MUST(Game::create(argv[0], config));
    gameFeatures();
    selectionContracts();
    scene_systems::defaults(runtime);
    scene_systems::lifecycle(runtime);
    levels(runtime);
#if ALPHA_PORTABLE_LUA && ALPHA_HAS_STATIC_REFLECTION
    screen(runtime);
#endif
    if constexpr (Game::hasLua)
        reload(runtime);
    MUST(runtime.shutdown());
}
