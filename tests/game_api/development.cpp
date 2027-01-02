#include "../Check.hpp"
#include "../../src/tools/editor/play/PlayAdapter.hpp"
#include <Alpha/Engine/Game.hpp>
#include <Alpha/Engine/SceneApplication.hpp>
#include <LevelControls.hpp>
#include <ComponentReflection.hpp>
#include "features.hpp"
#include <Alpha/Engine/LuaUI.hpp>
#include <Alpha/Engine/JsonUI.hpp>
#include <Alpha/Engine/CanvasExport.hpp>
#include <TestCanvas.hpp>
#if TEST_COLUMN_EXPORT
#include <TestColumn.hpp>
#endif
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

struct Ambiguous {
    Status start(Runtime&, Scenes&);
    Status update(Runtime&, Scenes&, float, const Input::Command&);
    Status update(int);
};
struct SampleInput {
    static constexpr auto phase = Game::Phase::Input;
    Status update(Runtime&, Scenes& scenes, float, const Input::Command&) {
        scenes.calls += "input ";
        return {};
    }
};
struct ClockSystem {
    static constexpr auto phase = Game::Phase::Animation;
    Status update(Runtime&, Scenes& scenes, float dt) {
        CHECK(dt == .01f);
        scenes.calls += "clock ";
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
static_assert(!Registered<Ambiguous>);
static_assert(Game::SceneSystem<Motion, Scenes, Input>);
static_assert(std::same_as<Game::SystemRegistry<Copy, Motion>::Pipeline, Game::SystemPipeline<Copy, Motion>>);
static_assert(Registered<Motion, Camera, Overlay>);
static_assert(!Registered<Camera> && !Registered<Motion, Motion>);
static_assert(!Registered<Motion, Camera, Duplicate> && !Registered<Motion, Copy>);
static_assert(!Registered<Invalid> && !Registered<Empty>);
struct LegacyAlias : Late { using After = int; };
static_assert(Registered<LegacyAlias, Early>);
static_assert(std::same_as<Game::SystemRegistry<LegacyAlias, Early>::Pipeline,
                           Game::SystemPipeline<Early, LegacyAlias>>);
static_assert(!Game::scene_detail::waitsFor<LegacyAlias, Early>());
static_assert(sizeof(Game::SystemPipeline<LegacyAlias, Early>) > 0);
struct InvalidPrepare {
    static Status prepare(const Gameplay::Scenes::Pending&, int&);
    Status start(Runtime&, Gameplay::Scenes&);
};
static_assert(!Game::SceneSystem<InvalidPrepare, Gameplay::Scenes, Input>);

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
    Game::SceneApplication<Scenes, Input, CustomPhase, Motion, SampleInput, ClockSystem> custom;
    MUST(custom.start(game));
    MUST(custom.frame(game, .01f));
    CHECK(custom.scenes.calls == "spawn input systems move clock scene ");
}
}

#include "system_batches.hpp"

namespace starter_systems {
using Gameplay::Scenes;
using Gameplay::Components::Velocity;
using Gameplay::Components::PlayerInput;

struct Drive {
    static constexpr auto phase = Game::Phase::Input;
    inline static unsigned prepared{};
    inline static bool reject{};
    unsigned frames{};
    static Status prepare(const Scenes::Pending& pending, Scenes::BodyBudget&) {
        ++prepared;
        CHECK(pending.size() && pending.object(0));
        return {};
    }
    Status start(Runtime&, Scenes&) {
        CHECK(prepared > 0);
        if (reject) return fail("Rejected starter scene");
        return {};
    }
    Status update(Runtime& runtime, Scenes& scenes, float, const GameInput& keys,
                  const Gameplay::LevelInputSystem::Resource& ports) {
        if (ports.destination != scenes.count()) return {};
        CHECK(keys.held(GameButton::Left) && ports.read(2).held(GameButton::Right));
        scenes.object(runtime, 0)->getComponent<Velocity>()->x = 8.f * ++frames;
        return {};
    }
};

struct Observe {
    static constexpr auto phase = Game::Phase::Animation;
    inline static float x{};
    Status update(Runtime& runtime, Scenes& scenes, float, const GameInput&) {
        x = scenes.object(runtime, 0)->transform().position.x;
        return {};
    }
};

void schedule(Runtime& runtime) {
    Scenes scenes;
    Gameplay::StarterSchedule<Game::SystemRegistry<Observe, Drive>> schedule;
    MUST(schedule.start(runtime, scenes));
    CHECK(Drive::prepared == 1);
    auto* dock = scenes.object(runtime, 0);
    MUST(dock->addComponent(Velocity{}));
    MUST(dock->addComponent(PlayerInput{2}));
    unsigned primary{};
    auto keys = [&](unsigned port) {
        if (!port) ++primary;
        return GameInput{static_cast<unsigned short>(port == 2 ? GameButton::Right : GameButton::Left)};
    };
    MUST(schedule.update(runtime, scenes, .125f, keys));
    CHECK(primary == 1 && Observe::x == 173.5f);
    Drive::reject = true;
    const auto revision = scenes.revision();
    auto start = [](unsigned) { return GameInput{0, static_cast<unsigned short>(GameButton::Start)}; };
    auto result = schedule.update(runtime, scenes, .125f, start);
    CHECK(!result && result.error() == "Rejected starter scene");
    CHECK(Drive::prepared == 2 && scenes.revision() == revision && scenes.object(runtime, 0) == dock);
    const auto resumed = dock->transform().position.x;
    MUST(schedule.update(runtime, scenes, .125f, keys));
    CHECK(primary == 2 && Observe::x == resumed + 14.5f);
    Drive::reject = false;
    MUST(schedule.update(runtime, scenes, .125f, start));
    CHECK(Drive::prepared == 3 && !std::strcmp(scenes.name(), "Beacon"));
}
}

namespace play_adapter {
struct Minimal {
    inline static unsigned frames{};
    Status start(Runtime&) { frames = 0; return {}; }
    Status frame(Runtime&, float) { ++frames; return {}; }
};

struct WithScenes {
    struct {
        unsigned page{};
        Levels::View view;
        void source(const Levels::Level*, unsigned, unsigned first) { page = first; }
        const char* name() const { return "In game"; }
        unsigned index() const { return page; }
        Status draw(Runtime&) { return view.width == 700 ? Status{} : fail("Wrong viewport"); }
    } scenes;
    Status start(Runtime&) { return scenes.page == 1 ? Status{} : fail("Wrong initial scene"); }
    Status frame(Runtime&, float) { scenes.page = 0; return {}; }
};

void check(Runtime& runtime) {
    const Levels::Level levels[]{{"First", nullptr, 0}, {"Second", nullptr, 0}};
    using Plain = Editor::PlayAdapter<Minimal>;
    auto* game = Plain::create(levels, 2, 1);
    CHECK(game);
    MUST(Plain::start(game, runtime));
    MUST(Plain::frame(game, runtime, .01f));
    Plain::view(game, {});
    MUST(Plain::paint(game, runtime));
    CHECK(Minimal::frames == 1 && !Plain::object(game, runtime, 0));
    CHECK(Plain::index(game) == 1 && !std::strcmp(Plain::scene(game), "Second"));
    Plain::destroy(game);

    using Mapped = Editor::PlayAdapter<WithScenes>;
    CHECK(!Mapped::create(levels, 2, 2));
    game = Mapped::create(levels, 2, 1);
    CHECK(game);
    MUST(Mapped::start(game, runtime));
    Mapped::view(game, {0, 0, 700, 300});
    MUST(Mapped::paint(game, runtime));
    MUST(Mapped::frame(game, runtime, .01f));
    CHECK(Mapped::index(game) == 0 && !std::strcmp(Mapped::scene(game), "In game"));
    Mapped::destroy(game);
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

void componentProperties() {
    // The scene inspector visits one named field at a time, while the save
    // archive builds one schema from all members in a single visit.
    static_assert(fixedSchema<Physics::ContinuousCollision>() && fixedSchema<Physics::Joint2D>() &&
                  fixedSchema<Physics::Joint3D>() && fixedSchema<Physics::MeshCollider3D>() &&
                  fixedSchema<Physics::ConvexCollider3D>() && fixedSchema<AudioSource>());
    using Gameplay::Layout::setProperty;
    using Gameplay::Layout::Property;
    struct Fields {
        enum class Mode { Off = -1, Follow = 4 };
        Mode mode{Mode::Off};
        char label[12]{};
        AssetRef<Model> mesh;
        unsigned long long serial{};
        long long signedId{};
        bool visible{};
    } fields;
    const Property values[]{{"mode", 4}, {"label", "Actor"}, {"mesh", "models/actor.obj"},
                            {"serial", "18446744073709551615"}, {"signedId", "-9223372036854775808"},
                            {"visible", 1}};
    const Property sound[]{{"clip", "audio/bell.adpcm"}, {"volume", .75}};
    const Property invalid[]{{"nearDistance", 5}, {"farDistance", 1}};
    CHECK(Gameplay::Layout::configure({"AudioSource", sound, 2}, nullptr));
    CHECK(!Gameplay::Layout::configure({"AudioSource", invalid, 2}, nullptr));
    unsigned visited{};
    Gameplay::Layout::properties(fields, [&](const char* name, auto& field) {
        CHECK(visited < std::size(values) && values[visited].matches(name));
        CHECK(setProperty(field, values[visited++]));
    });
    CHECK(visited == std::size(values) && fields.mode == Fields::Mode::Follow);
    CHECK(fields.visible && fields.mesh.path == "models/actor.obj" && !std::strcmp(fields.label, "Actor"));
    CHECK(fields.serial == ~0ull && fields.signedId == (std::numeric_limits<long long>::min)());
    CHECK(!setProperty(fields.mode, {"mode", 2}) && fields.mode == Fields::Mode::Follow);
    CHECK(!setProperty(fields.visible, {"visible", 2}));
    CHECK(!setProperty(fields.serial, {"serial", "18446744073709551616"}));
    CHECK(!setProperty(fields.signedId, {"signedId", "-9223372036854775809"}));
    CHECK(!setProperty(fields.label, {"label", "Too long for this field"}));
    CHECK(!setProperty(fields.mesh, {"mesh", "../invalid.obj"}));
    CHECK(!std::strcmp(fields.label, "Actor") && fields.mesh.path == "models/actor.obj");
}

namespace {
struct SharedMotion {
    inline static unsigned starts{}, steps{};
    static void startEach(Transform&) { ++starts; }
    static void updateEach(float dt, GameInput, const Transform&) {
        CHECK(dt > 0);
        ++steps;
    }
};
struct InvalidMotion {
    static void updateEach(float, Transform&, const Transform&);
};
static_assert(!Game::SceneSystem<InvalidMotion, Gameplay::Scenes, scene_systems::Input>);
}

void sceneOwnership(Runtime& game) {
    using Scenes = Gameplay::Scenes;
    using Id = decltype(std::declval<GameObject&>().id());
    static Id transient{}, retained{};
    static bool reject{};
    struct Spawn {
        Status start(Runtime& runtime, Scenes&) {
            CHECK_ERROR(runtime.createPersistentObject("Invalid"));
            if (reject) return fail("Reject transition");
            return {};
        }
        Status update(Runtime& runtime, Scenes& scenes, float, const scene_systems::Input::Command&) {
            auto* child = MUST(runtime.createObject("Dynamic"));
            transient = child->id();
            if (!retained) retained = MUST(runtime.createPersistentObject("Retained"))->id();
            CHECK(scenes.object(runtime, scenes.objectCount() - 1) == child);
            return {};
        }
    };
    SharedMotion::starts = SharedMotion::steps = 0;
    Game::SceneApplication<Scenes, scene_systems::Input, scene_systems::Empty, Spawn, SharedMotion> app;
    auto& scenes = app.scenes;
    CHECK_ERROR(scenes.spawn(game, "No scene"));
    MUST(app.start(game));
    const auto initial = scenes.objectCount();
    for (unsigned step = 0; step < 128; ++step) {
        MUST(app.frame(game, .01f));
        CHECK(scenes.objectCount() == initial + 1);
        CHECK(SharedMotion::starts && SharedMotion::steps);
        SharedMotion::starts = SharedMotion::steps = 0;
        bool found = false;
        MUST(scenes.each<Transform>(game, [&](unsigned, auto& item, Transform&) -> Status {
            found |= item.id() == transient;
            CHECK(item.id() != retained);
            return {};
        }));
        CHECK(found);
        if (!step) {
            reject = true;
            CHECK_ERROR(scenes.load(game, "Beacon"));
            CHECK(game.findObject(transient) && game.findObject(retained));
            reject = false;
        }
        MUST(scenes.load(game, "Harbor"));
        CHECK(!game.findObject(transient) && game.findObject(retained));
        CHECK(scenes.objectCount() == initial);
    }
    MUST(game.destroyObject(retained));
    auto* lens = MUST(scenes.spawn(game, "Lens"));
    MUST(lens->addComponent(Camera3D{70.f, 1}));
    CHECK(scenes.camera(game) == int(initial));
    for (unsigned i = 0; i < 512; ++i) {
        auto id = MUST(scenes.spawn(game, "Particle"))->id();
        MUST(game.destroyObject(id));
    }
    CHECK(scenes.objectCount() <= initial + 16 && scenes.object(game, initial) == lens);
    scenes.abortActivation(game);
}

void levels(Runtime& game) {
    struct Value { unsigned index, value; };
    Gameplay::Scenes::Storage::Indexed<Value, "Velocity"> values;
    CHECK(values.append({4, 11}) && !values.append({4, 22}));
    values.eraseIf([](const Value& v) { return v.value == 22; });
    CHECK(values.size() == 1 && values.find(4) && values.find(4)->value == 11);
    static bool rejectStartup{};
    static std::string emptySave;
    emptySave = MUST(game.serializeGame());
    const auto widgets = game.ui().size();
    static decltype(std::declval<GameObject&>().id()) extra{};
    static unsigned prepared{};
    static decltype(extra) previousId{}, owned{};
    static Transform* oldTransform{};
    struct Overlay {
        static Status prepare(const Gameplay::Scenes::Pending& pending, Gameplay::Scenes::BodyBudget&) {
            ++prepared;
            if (!pending.size()) return fail("Missing objects");
            return {};
        }
        Status start(Runtime& runtime, Gameplay::Scenes& scenes) {
            if (prepared == 1) CHECK_ERROR(scenes.load(runtime, "Beacon"));
            auto object = runtime.createObject("Startup");
            if (!object) return fail(object.error());
            if (rejectStartup) {
                CHECK_ERROR(runtime.deserializeGame(emptySave));
                CHECK(runtime.ui().createObject());
#if ALPHA_PHYSICS_2D || ALPHA_PHYSICS_3D
                scenes.pixelsPerUnit = 92;
#endif
                if (previousId) {
                    CHECK(!runtime.findObject(previousId) && !runtime.findObject(owned));
                    CHECK_ERROR(runtime.destroyObject(previousId));
                    runtime.each<Transform>([](Transform& t) { CHECK(&t != oldTransform); });
                }
                extra = (*object)->id();
                return fail("Rejected scene");
            }
            owned = (*object)->id();
            return {};
        }
        Status draw(Runtime&, Gameplay::Scenes&) { return {}; }
    };
    Game::SceneApplication<Gameplay::Scenes, scene_systems::Input, scene_systems::Empty, Overlay> app;
    auto& scenes = app.scenes;
    auto count = [&] {
        unsigned total = 0;
        game.each<Rectangle>([&](Rectangle&) { ++total; });
        return total;
    };
    rejectStartup = true;
    CHECK_ERROR(app.start(game));
    CHECK(game.ui().size() == widgets);
#if ALPHA_PHYSICS_2D || ALPHA_PHYSICS_3D
    CHECK(scenes.pixelsPerUnit == 16);
#endif
    CHECK(!scenes.loaded() && count() == 0 && extra && !game.findObject(extra));
    rejectStartup = false;
    prepared = 0;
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
    previousId = previous;
    oldTransform = &scenes.object(game, 0)->transform();
    const auto firstOwned = owned;
    CHECK(scenes.object(game, scenes.objectCount() - 1) == game.findObject(owned));
    bool visitedStartup = false;
    Gameplay::Scenes::Selection<ComponentMatch::All, Transform> transforms;
    MUST(transforms.each(scenes, game, [&](unsigned, auto& obj) { visitedStartup |= obj.id() == owned; }));
    CHECK(visitedStartup);
    CHECK(prepared == 1);
    rejectStartup = true;
    CHECK_ERROR(scenes.load(game, "Beacon"));
    rejectStartup = false;
    CHECK(game.ui().size() == widgets);
    CHECK(prepared == 2 && game.findObject(firstOwned));
    CHECK(extra && !game.findObject(extra));
    CHECK(scenes.loaded() && scenes.revision() == revision && count() == 4);
    CHECK(scenes.object(game, 0)->id() == previous && !std::strcmp(scenes.name(), "Harbor"));
    scenes.prepareWith([](const Gameplay::Scenes::Pending& pending, Gameplay::Scenes::BodyBudget&) -> Status {
        CHECK(pending.size() > 0 && pending.object(0));
        return fail("Preflight rejected scene");
    });
    CHECK_ERROR(scenes.load(game, "Beacon"));
    CHECK(scenes.loaded() && scenes.revision() == revision && count() == 4);
    CHECK(scenes.object(game, 0)->id() == previous);
    scenes.prepareWith(nullptr);
    MUST(scenes.load(game, "Harbor"));
    CHECK(!game.findObject(firstOwned) && game.findObject(owned));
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
    CHECK(camera && camera->getComponent<Camera3D>() && camera->getComponent<Camera3D>()->verticalFov == 48);
    using Primitive = Levels::Primitive3D;
    auto* platform = scenes.object(game, 1);
    auto* peak = scenes.object(game, 3);
    CHECK(platform && peak);
    const auto* cube = platform->getComponent<Primitive>();
    const auto* pyramid = peak->getComponent<Primitive>();
    CHECK(cube && cube->shape == Primitive::Shape::Cube && cube->color == 0x52798a);
    CHECK(pyramid && pyramid->shape == Primitive::Shape::Pyramid);
    auto* lens = MUST(platform->addComponent(Camera3D{74.5f, 1}));
    CHECK(scenes.camera(game) == 1 && platform->transform().scale.x == 4.5f);
    lens->priority = 0;
    CHECK(scenes.camera(game) == 0);
    camera->setActive(false);
    CHECK(scenes.camera(game) == 1);
    camera->setActive(true);
    MUST(platform->removeComponent<Camera3D>());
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
void styleScopes(UI::GameCanvas& canvas) {
    UI::JsonScreen json(canvas);
    CHECK_ERROR(json.open(R"({"type":"Canvas","scope":"Parent"})"));
    CHECK_ERROR(json.open(R"({"type":"Canvas","scope":"Children","style":"Missing"})"));
    MUST(json.open(R"({"type":"Canvas","theme":"Walnut","children":[
        {"type":"Label","id":"branch","style":"Pine","scope":"Subtree","children":[
            {"type":"Label","id":"self","style":"Slate","children":[{"type":"Label","id":"below"}]},
            {"type":"Label","id":"inner","style":"Original","scope":"Children","children":[
                {"type":"Label","id":"child","style":"Inherit","color":"#112233","children":[{"type":"Label","id":"deep"}]}]},
            {"type":"Label","id":"outer","style":"Plum","scope":"Descendants","children":[
                {"type":"Label","id":"level","children":[{"type":"Label","id":"leaf"}]}]}]},
        {"type":"Label","id":"sibling"}]})"));
    auto color = [&](const char* id) { return json.find(id)->getComponent<UI::Label>()->color; };
    auto text = [](const char* style) { return (UI::widgetStyle(style)->text << 8) | 255u; };
    CHECK(color("branch") == text("Pine") && color("self") == text("Slate") && color("below") == text("Pine"));
    CHECK(color("inner") == text("Pine") && color("child") == 0x112233ff && color("deep") == text("Pine"));
    CHECK(color("outer") == text("Pine") && color("level") == text("Plum") && color("leaf") == text("Plum"));
    CHECK(color("sibling") == text("Walnut"));
    json.close();
    UI::LuaScreen lua(canvas);
    CHECK_ERROR(lua.open("ui:mount(Canvas{scope=false})"));
    CHECK_ERROR(lua.open("ui:mount(Canvas{scope='Parent'})"));
    CHECK_ERROR(lua.open("ui:mount(Canvas{scope='Descendants',style='Missing'})"));
    MUST(lua.open(R"(
        ui:mount(Canvas{theme="Walnut",
            Label{id="branch",style="Pine",scope="Subtree",
                Label{id="self",style="Slate",Label{id="below"}},
                Label{id="inner",style="Original",scope="Children",
                    Label{id="child",style="Inherit",color="#112233",Label{id="deep"}}},
                Label{id="outer",style="Plum",scope="Descendants",Label{id="level",Label{id="leaf"}}}},
            Label{id="sibling"}})
        local function color(id) return ui:widget(id):getComponent("Label").color end
        assert(color("branch") ~= color("self") and color("branch") == color("below"))
        assert(color("inner") == color("branch") and color("child") == 0x112233ff and color("deep") == color("branch"))
        assert(color("outer") == color("branch") and color("level") ~= color("branch") and color("leaf") == color("level"))
        assert(color("sibling") ~= color("branch"))
    )"));
    MUST(lua.close());
    CHECK(canvas.size() == 0);
}

void sharedWidgets() {
    UI::GameCanvas canvas;
    UI::WidgetTree host(canvas);
    const auto root = host.node("Canvas", 0);
    const auto slot = host.node("Group", root);
    CHECK(slot && host.publish("hud") && host.name(slot, "slot"));
    CHECK(host.set(slot, "Group", "x", 42));
    CHECK(host.set(slot, "Group", "width", 180));
    CHECK(!host.name(root, "slot"));
    UI::JsonScreen dialog(canvas);
    CHECK_ERROR(dialog.open(R"({"type":"Canvas","screen":"hud"})"));
    CHECK_ERROR(dialog.open(R"({"type":"Canvas","screen":"bad","readFrom":"invalid"})"));
    CHECK(!canvas.widget("bad"));
    CHECK_ERROR(dialog.open(R"({"type":"Canvas","screen":"dialog","attachTo":"missing#slot"})"));
    MUST(dialog.open(R"({"type":"Canvas","screen":"dialog","attachTo":"hud#slot","children":[
        {"type":"Label","id":"title","text":"first","writeTo":"menu#caption.Label.text"},
        {"type":"ProgressBar","id":"progress","readFrom":"menu#volume.Slider.value"}
    ]})"));
    auto* panel = canvas.widget("dialog");
    CHECK(panel && panel->getComponent<UI::RectTransform>()->parent == slot);
    CHECK(!canvas.reparent(root, panel->id()));
    CHECK(!canvas.reparent(slot, dialog.find("title")->id()));
    CHECK(!canvas.reparent(slot, ~0u));
    UI::LuaScreen menu(canvas);
    CHECK_ERROR(menu.open("ui:mount(Canvas{screen='dialog'})"));
    MUST(menu.open(R"(
        ui:mount(Canvas{screen="menu",Label{id="caption"}, Slider{id="volume",value=0.25}})
        local title = ui:widget("dialog","title")
        assert(title and not ui:widget("absent","title"))
        local extra = ui:createObject()
        assert(ui:name(extra, "extra") and ui:widget("extra").id == extra.id)
        assert(not ui:name(extra, "extra"))
        assert(ui:destroyObject(extra) and not ui:widget("menu","extra"))
        assert(not ui:destroyObject(title))
        title:getComponent("Label").text = "Lua"
        assert(ui:attach(ui:widget("caption"), ui:widget("hud","slot")))
        assert(not ui:attach(ui:widget("hud","slot"), title))
        return function()
            assert(not title:getComponent("Label"))
            assert(ui:widget("dialog","title"):getComponent("Label").text == "new")
        end
    )"));
    CHECK(canvas.widget("dialog", "title") == dialog.find("title"));
    CHECK(!std::strcmp(dialog.find("title")->getComponent<UI::Label>()->text, "Lua"));
    CHECK(canvas.widget("menu", "volume") == menu.find("volume"));
    auto paint = [](int, int, int, int, unsigned) { return true; };
    MUST(canvas.frame(320, 240, {}, paint));
    CHECK(!std::strcmp(menu.find("caption")->getComponent<UI::Label>()->text, "Lua"));
    CHECK(dialog.find("progress")->getComponent<UI::ProgressBar>()->value == .25f);
    const auto title = dialog.find("title")->id();
    CHECK(host.access(title)->set(title, "Label", "text", "C++"));
    MUST(canvas.frame(320, 240, {}, paint));
    CHECK(!std::strcmp(menu.find("caption")->getComponent<UI::Label>()->text, "C++"));
    CHECK(host.destroy(slot));
    CHECK(!canvas.widget("hud", "slot"));
    CHECK(!menu.find("caption")->getComponent<UI::RectTransform>()->parent);
    CHECK(!canvas.widget("dialog")->getComponent<UI::RectTransform>()->parent);
    dialog.close();
    CHECK(!canvas.widget("dialog") && !host.access(title));
    MUST(dialog.open(R"({"type":"Canvas","screen":"dialog","children":[{"type":"Label","id":"title","text":"new"}]})"));
    MUST(menu.update(.016f));
    dialog.close();
    MUST(menu.close());
    host.clear();
    CHECK(!canvas.size() && !canvas.widget("menu"));
    TestCanvas generated(canvas);
    CHECK(generated.open() && generated.publish("generated"));
    CHECK(canvas.widget("generated","ok") == generated.find("ok"));
    generated.close();
    CHECK(!canvas.size() && !canvas.widget("generated"));
}

void screen(Runtime& game) {
    auto& canvas = game.ui();
    sharedWidgets();
    styleScopes(canvas);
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
    UI::JsonScreen json(canvas);
    MUST(json.open(R"({"type":"Canvas","children":[
        {"type":"Button","id":"ok","width":22,"height":22,"text":"AA AA","wrapText":true,
         "fontSize":10,"color":"#aabbcc","children":[{"type":"Icon","id":"icon","width":4}]}
    ]})"));
    CHECK(canvas.size() == 3);
    auto* ok = json.find("ok");
    CHECK(ok && ok->getComponent<UI::Button>() && ok->getComponent<UI::Label>()->wrapText);
    CHECK(ok->getComponent<UI::Label>()->color == 0xaabbccff);
    CHECK(json.find("icon")->getComponent<UI::RectTransform>()->parent == ok->id());
    auto captureTree = [&] {
        std::vector<std::array<unsigned,5>> pixels;
        MUST(canvas.frame(320, 240, {}, [&](int x, int y, int w, int h, unsigned color) {
            pixels.push_back({unsigned(x),unsigned(y),unsigned(w),unsigned(h),color});
            return true;
        }));
        return pixels;
    };
    const auto expected = captureTree();
    CHECK(!expected.empty());
    json.close();
    {
        UI::WidgetTree a(canvas), b(canvas);
        const auto root = a.node("Canvas", 0);
        const auto foreign = b.node("Canvas", 0);
        const auto first = a.node("Button", root);
        const auto last = a.node("Button", root);
        CHECK(root && foreign && first && last);
        CHECK(!a.create(UI::RectTransform{.parent=foreign}, UI::Button{}));
        CHECK(!a.set(first, "Button", "parent", foreign));
        CHECK(!a.set(first, "Button", "parent", (1ull << 32) | root));
        CHECK(!a.set(first, "RectTransform", "parent", first));
        CHECK(a.set(first, "Button", "parent", last));
        CHECK(!a.set(last, "Button", "parent", first));
        CHECK(a.find(last)->getComponent<UI::RectTransform>()->parent == root);
        CHECK(a.set(first, "RectTransform", "parent", root));
        CHECK(!a.find(foreign) && !b.destroy(first));
        CHECK(!a.set(first, "Invalid", "width", 81));
        CHECK(!a.set(first, "Invalid", "material", "bad.mat"));
        CHECK(!a.find(first)->getComponent<UI::Brush>());
        CHECK(!a.set(first, "Slider", "width", 81));
        CHECK(canvas.destroyObject(*a.find(first)));
        CHECK(a.size() == 2 && a.at(1) == a.find(last) && b.size() == 1);
        CHECK(!a.destroy(first) && a.find(last));
        const auto reused = b.node("Button", foreign);
        CHECK(reused && reused != first && !a.find(first) && !a.find(reused));
        auto* rect = a.find(last)->getComponent<UI::RectTransform>();
        auto initial = captureTree();
        CHECK(!initial.empty() && captureTree() == initial);
        rect->x = 12;
        CHECK(captureTree() != initial);
        rect->parent = last;
        CHECK_ERROR(canvas.frame(320, 240, {}, [](int,int,int,int,unsigned) { return true; }));
        rect->parent = root;
        rect->x = 0;
        CHECK(captureTree() == initial);
        a.find(root)->getComponent<UI::Canvas>()->visible = false;
        CHECK(captureTree().size() < initial.size());
    }
    {
        UI::WidgetTree tree(canvas);
        auto root = tree.node("Canvas", 0);
        auto button = tree.node("Button", root);
        CHECK(button && !tree.set(button, "Button", "material", std::string(1024, 'x').c_str()));
        CHECK(!tree.find(button)->getComponent<UI::Brush>());
        auto child = tree.node("Button", button);
        auto nested = tree.node("Button", child);
        CHECK(child && nested && tree.destroy(button));
        CHECK(!tree.find(child) && !tree.find(nested) && tree.size() == 1);
        CHECK(UI::CanvasExport::lua(tree));
        unsigned ids[130]{};
        for (auto& id : ids) {
            id = tree.node("Button", root);
            CHECK(id && tree.set(id, "Button", "width", 81));
        }
        for (unsigned i : {0u, 64u, 129u}) {
            CHECK(tree.set(ids[i], "Button", "text", "Start"));
            CHECK(tree.set(ids[i], "Button", "material", "menu.mat"));
            CHECK(tree.find(ids[i])->getComponent<UI::RectTransform>()->width == 81);
            CHECK(tree.destroy(ids[i]));
            auto next = tree.node("Button", root);
            CHECK(next && !tree.find(next)->getComponent<UI::Brush>() && !tree.find(next)->getComponent<UI::Label>());
        }
    }
    TestCanvas compiled(canvas);
    CHECK(compiled.open());
    CHECK(compiled.find("ok") && compiled.find("icon"));
    CHECK(captureTree() == expected);
    compiled.close();
    MUST(json.open(R"({"type":"Column","width":240,"padding":6,"gap":4,"background":"#0b192c","children":[
        {"type":"Button","id":"ok","height":38,"text":"ALPHA UI","fontSize":8},
        {"type":"Label","id":"icon","height":18,"text":"COLUMN","fontSize":8}]})"));
    CHECK(json.find("icon")->getComponent<UI::RectTransform>()->y == 48);
    {
        UI::WidgetTree tree(canvas);
        UI::WidgetTree::Mount mount(tree);
        const auto root = tree.node("Column", 0);
        const auto a = tree.node("Button", root);
        const auto b = tree.node("Button", root);
        const auto c = tree.node("Button", root);
        CHECK(mount.finish());
        auto rect = [&](unsigned id) { return tree.find(id)->getComponent<UI::RectTransform>(); };
        const float y = rect(a)->y, step = rect(b)->y - y, height = rect(root)->height;
        CHECK(canvas.destroyObject(*tree.find(a)));
        CHECK(tree.at(1) == tree.find(b) && tree.at(2) == tree.find(c));
        CHECK(rect(b)->y == y && rect(c)->y == y + step && rect(root)->height == height - step);
    }
    const auto column = captureTree();
    json.close();
    CHECK_ERROR(panel.open("ui:mount(Canvas{Label{size=12,fontSize=18}})"));
    {
        UI::WidgetTree tree(canvas);
        {
            UI::WidgetTree::Mount mount(tree);
            auto candidate = tree.create();
            CHECK(candidate && !tree.component(candidate + 1, "Column", true));
            CHECK(tree.component(candidate, "Column", true));
        }
        tree.clear();
        {
            UI::WidgetTree::Mount mount(tree);
            auto root = tree.node("Column", 0);
            CHECK(root && tree.set(root, "Column", "width", 240));
            CHECK(tree.set(root, "Column", "anchor", "bottomRight"));
            CHECK(tree.set(root, "Column", "padding", 6));
            CHECK(tree.set(root, "Column", "gap", 4));
            CHECK(tree.set(root, "Column", "background", "#0b192c"));
            auto button = tree.node("Button", root);
            CHECK(button && tree.set(button, "Button", "text", "OK"));
            auto label = tree.node("Label", root);
            CHECK(label && tree.set(label, "Label", "text", "Test"));
            CHECK(mount.finish());
            auto* bounds = tree.find(root)->getComponent<UI::RectTransform>();
            CHECK(bounds && bounds->width == 240);
            bounds->width = 300;
            bounds->x = -4;
            bounds->y = -8;
        }
        auto pixels = captureTree();
        CHECK(!pixels.empty());
        auto lua = MUST(UI::CanvasExport::lua(tree));
        CHECK(lua.starts_with("ui:mount(Column{"));
        CHECK(lua.contains("width=300,"));
        CHECK(lua.contains("x=-4,") && lua.contains("y=-8,"));
        tree.clear();
        MUST(panel.open(lua.data(), unsigned(lua.size())));
        CHECK(captureTree() == pixels);
        MUST(panel.close());
    }
    MUST(panel.open(R"(
        ui:mount(Column{width=240,padding=6,gap=4,background="#0b192c",
            Button{id="ok",height=38,text="ALPHA UI",fontSize=8},
            Label{id="icon",height=18,text="COLUMN",fontSize=8}})
        assert(ui:widget("ok"):getComponent("Label").text == "ALPHA UI")
    )"));
    CHECK(captureTree() == column);
    MUST(panel.close());
#if TEST_COLUMN_EXPORT
    TestColumn generated(canvas);
    CHECK(generated.open());
    CHECK(captureTree() == column);
    generated.close();
#endif
    MUST(json.open(R"({"type":"Column","children":[{"type":"Button","id":"go","text":"Go"},{"type":"Label","id":"label","text":"Hello"}]})"));
    CHECK(json.find("go")->getComponent<UI::RectTransform>()->height == 44);
    CHECK(json.find("label")->getComponent<UI::Label>()->size == 18);
    json.close();
    CHECK_ERROR(json.open(R"({"type":"Column","width":10,"padding":6,"children":[]})"));
    CHECK_ERROR(panel.open("ui:mount(Column{anchor='bad'})"));
    CHECK(canvas.size() == 0);
    CHECK_ERROR(json.open(R"({"type":"Canvas","children":[{"type":"Label","id":"x","wrapText":1}]})"));
    CHECK(!json.find("x") && canvas.size() == 0);
    MUST(panel.open(R"(ui:mount(Canvas{
        Button{width=22,height=22,text="AA AA",wrapText=true,fontSize=10,color="#aabbcc",Icon{width=4}}
    }))"));
    CHECK(captureTree() == expected);
    MUST(panel.close());
    {
        UI::WidgetTree tree(canvas);
        const auto root = tree.create(UI::Canvas{});
        CHECK(root);
        const auto button = tree.create(UI::RectTransform{.parent=root,.width=22,.height=22}, UI::Button{},
                                        UI::Label{.text="AA AA",.color=0xaabbccff,.wrapText=true});
        CHECK(button);
        CHECK(tree.create(UI::RectTransform{.parent=button,.width=4}, UI::Icon{}));
        CHECK(captureTree() == expected);
        auto lua = MUST(UI::CanvasExport::lua(tree));
        UI::GameCanvas::Journal pending;
        CHECK_ERROR(canvas.withRollback(pending, [&]() -> Status {
            CHECK(!tree.create());
            tree.clear();
            CHECK(tree.size() == 3);
            UI::WidgetTree next(canvas);
            CHECK(next.create(UI::Canvas{}));
            return fail("Rejected");
        }));
        CHECK(tree.find(root) && canvas.size() == 3 && captureTree() == expected);
        tree.clear();
        MUST(panel.open(lua.data(), unsigned(lua.size())));
        CHECK(captureTree() == expected);
        MUST(panel.close());
    }
    CHECK(canvas.size() == 0);
    CHECK_ERROR(json.open(R"({"type":"Canvas","children":[{"type":"Button","id":"ok","children":[
        {"type":"Label","id":"ok"}]}]})"));
    CHECK(canvas.size() == 0 && !json.find("ok"));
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
    config.workers = 2;
    auto runtime = MUST(Game::create(argv[0], config));
    gameFeatures();
    parallelLighting(runtime);
    selectionContracts();
    scene_systems::defaults(runtime);
    scene_systems::lifecycle(runtime);
    system_batches::check(runtime);
    play_adapter::check(runtime);
    componentProperties();
    sceneOwnership(runtime);
    levels(runtime);
    starter_systems::schedule(runtime);
#if ALPHA_PORTABLE_LUA && ALPHA_HAS_STATIC_REFLECTION
    screen(runtime);
#endif
    if constexpr (Game::hasLua)
        reload(runtime);
    MUST(runtime.shutdown());
}
