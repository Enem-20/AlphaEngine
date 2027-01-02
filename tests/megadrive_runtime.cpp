// Freestanding 68000 integration test. No MMIO in headless mode.
#include <Alpha/Engine/Engine.hpp>
#include <Alpha/Engine/ComponentRef.hpp>
#include <Alpha/Engine/TileScene2D.hpp>
#include <Alpha/Engine/ProjectSession.hpp>
#include "ArchetypeCheck.hpp"
using namespace Alpha::Engine;
using namespace Alpha::Engine::MegaDrive;
namespace {
#define CHECK(...) do { if (!(__VA_ARGS__)) return 1 + (__LINE__ - 1) % 255; } while (false)
constexpr float dt = 1.f / 60;
constexpr unsigned atlas = 0x12345678;
constexpr RomAsset assets[]{{"atlas", &atlas, sizeof atlas}};
Byte sram[GameSlot::storageSize];
static_assert(std::same_as<Alpha::Engine::detail::RuntimeName, const char*>);
static_assert(Alpha::Engine::detail::SceneNameTag<Alpha::Engine::detail::CartridgeTag>);
static_assert(!Alpha::Engine::detail::SceneNameTag<Sprite>);
static_assert(sizeof(RomHandle) == sizeof(unsigned));
static_assert(TileMaterial::fromIndex(42, 3).attributes() == 0x602a);
static_assert(TileMaterial::fromIndex(0, 1).texture() == TextureHandle{1});
static_assert(TileMaterial::textured(TextureHandle{43}, 2).attributes() == 0x402a);
constexpr TileActor actors[]{
    {24}, {2}, {17}, {13}, {36}, {25}, {42}, {8}, {7}, {9}, {10}, {11}, {12},
    {14}, {15}, {16}, {18}, {19}, {20}, {21}, {22}, {23}, {26}, {27}, {28}, {29},
    {30}, {31}, {32}, {33}, {34}, {35}, {37}, {38}, {39}, {40}, {41}
};
using Lookup = TileActors<actors>;
static_assert(Lookup::find<42>() == &actors[6] && !Lookup::find<3>());
static_assert(Lookup::index.bytes == 41);
int actorLookup() {
    // Keep the key dynamic on the cross-compiled 68000 probe.
    for (unsigned i = 0; i < Lookup::count; ++i) {
        volatile unsigned key = actors[i].id;
        CHECK(Lookup::find(key) == actors + i);
    }
    for (unsigned id : {0u, 1u, 3u, 43u, ~0u}) CHECK(!Lookup::find(id));
    return 0;
}
struct Words { unsigned id; Vec3 point; };
#if ALPHA_HAS_STATIC_REFLECTION
struct ReflectedScript {
    void Update(int) {}
private:
    void Update(FixedScriptContext&, float) {}
};
static_assert(FixedScript<ReflectedScript>);
static_assert(fixed_detail::wordRecord<Words>());
static_assert(!fixed_detail::wordRecord<Alpha::Engine::detail::CartridgeTag>());
static_assert(std::meta::bases_of(^^Alpha::Engine::detail::CartridgeTag,
                                std::meta::access_context::unchecked()).empty());
#endif

// Compare the reflected block encoder to the scalar wire format on a 68000.
int wordArchive() {
    constexpr Words input{0x12345678, {1.f, -2.f, 0.5f}};
    constexpr Byte expected[]{0x78, 0x56, 0x34, 0x12, 0, 0, 0x80, 0x3f,
                              0, 0, 0, 0xc0, 0, 0, 0, 0x3f};
    alignas(2) Byte buffer[FixedWriter::headerSize + 1 + sizeof(expected)]{};
    FixedWriter writer(buffer, sizeof buffer, 1);
    CHECK(writer.write(true, input) && writer.finish());
    auto* bytes = buffer + FixedWriter::headerSize + 1;
    CHECK(!std::memcmp(bytes, expected, sizeof expected));
    Words output{};
    auto shortRead = FixedReader::nested(bytes, sizeof(expected) - 1, 0);
    CHECK(!shortRead.read(output));
    auto reader = FixedReader::nested(bytes, sizeof expected, 0);
    CHECK(reader.read(output) && reader.finish() && !std::memcmp(&input, &output, sizeof input));
    return 0;
}
struct Script {
    unsigned state{};
    static inline unsigned awake{}, enable{}, start{}, update{}, disable{}, destroy{};
    void Awake() { ++awake; }
    void OnEnable() { ++enable; }
    void Start() { ++start; }
    Status Update(FixedScriptContext& context, float) {
        if (!context.getComponent<Body2D>() || !context.resources().loadResource("atlas"))
            return fail("Missing component or asset");
        if (context.input().held(GameButton::Up)) ++state;
        ++update;
        return {};
    }
    void OnDisable() { ++disable; }
    void OnDestroy() { ++destroy; }
};
using Host = CartridgeRuntime<3, Script, Body2D, Sprite>;
struct ShipScene {
    unsigned runtimeId;
    auto* object(Host& game, ObjectRef source) const {
        return source.id == 24 ? game.findObject(runtimeId) : nullptr;
    }
};
unsigned order{};
struct First {
    void update(Host&, float) { order = 1; }
};
struct Last {
    using After = Game::After<First>;
    Status update(Host&, float) {
        if (order != 1) return fail("Incorrect phase order");
        order = 2;
        return {};
    }
};

struct Counter {
    struct Resource { unsigned frames{}; };
    static void update(float, Resource& state) { ++state.frames; }
};
struct Observer {
    using After = Game::After<Counter>;
    struct Resource { unsigned total{}; };
    static Status update(float, const Counter::Resource& clock, Resource& state) {
        state.total += clock.frames;
        return {};
    }
};
struct Extra {
    Host* host;
    SaveExtension link;
    unsigned id, value{}, staged{};
    bool reject{};
    void bind() {
        link.bind(this, [](void* p, FixedWriter& out) -> Status {
            auto& self = *static_cast<Extra*>(p);
            if (self.host->loadGame("ONE") || self.host->reloadSettings()) return fail("Reentrant read");
            return out.write(self.id, self.value);
        }, [](void* p, FixedReader& in) -> Status {
            auto& self = *static_cast<Extra*>(p);
            unsigned savedId{};
            if (self.reject || !in.read(savedId, self.staged) || !self.link.contains(savedId)) return fail("Rejected");
            return {};
        }, [](void* p, bool commit) {
            auto& self = *static_cast<Extra*>(p);
            if (commit) self.value = self.staged;
        });
    }
};
int test() {
    Config cfg{.headless = true, .assets = assets, .assetCount = 1, .saveStorage = sram};
    auto result = Host::create(cfg);
    CHECK(result && !Host::create(cfg) && !Runtime::create(cfg));
    auto& game = *result;
    Alpha::Engine::detail::TypedScene<Alpha::Engine::detail::ScenePolicy<1, false, 1>, unsigned> empty;
    CHECK(empty.tick(0.f, {}, game.jobs()) && empty.tick(-0.f, {}, game.jobs()));
    CHECK(empty.tick(3.4e38f, {}, game.jobs()) && !empty.tick(-dt, {}, game.jobs()));
    CHECK(!empty.tick(__builtin_inff(), {}, game.jobs()) && !empty.tick(__builtin_nanf(""), {}, game.jobs()));
    CHECK(test::checkArchetype(game.jobs()));
    CHECK(!game.shouldQuit() && !game.windows().main() && game.capabilities()->saves);
    CHECK(game.graphicsInfo()->width == 320 && game.graphicsInfo()->height == 224);
    CHECK(!game.loadModule("X") && !game.watchModules());
    auto shared = game.shared();
    CHECK(shared.set("key", "value") && shared.get("key") && *shared.get("key") == "value");
    CHECK(shared.take("key") && !shared.take("key") && *shared.add("score", 2) == 2);
    CHECK(game.applySettings({true, true}) && game.saveSettings() && game.applySettings({}));
    CHECK(game.reloadSettings() && game.settings()->swapAB && game.currentSettings()->silent);
    CHECK(!game.saveGame(":prefs") && !game.loadGame("MISSING"));
    auto initial = game.assetRevision();
    CHECK(game.invalidateResource("atlas") && game.assetRevision() != initial);
    CHECK(game.loadResource("atlas") && !game.loadResource("missing"));
    const auto rom = game.resources().resolveResource("atlas");
    CHECK(rom && *rom == RomHandle{1});
    const auto view = game.resources().loadResource(*rom);
    CHECK(view && view->size() == sizeof atlas && !std::memcmp(view->data(), &atlas, sizeof atlas));
    CHECK(!game.resources().loadResource(RomHandle{}) && !game.resources().loadResource(RomHandle{2}));
    auto found = game.useAtlas<unsigned>("atlas");
    CHECK(found && **found == atlas && !game.useAtlas<char>("atlas"));
    CHECK(game.registerComponents<Script, Sprite, Body2D>() && !game.mayHaveComponent<Script>());
    CHECK(!game.createObject("1234567890123456"));
    unsigned rolled{};
    CHECK(!game.withObjectRollback([&]() -> Status {
        auto item = game.createObject("rolled");
        if (!item) return fail("Failed spawn");
        rolled = (*item)->id();
        if (game.createPersistentObject("invalid")) return {};
        return fail("Cancel");
    }));
    CHECK(rolled && !game.findObject(rolled));
    auto owner = game.createObject("ship");
    CHECK(owner && (*owner)->id() != rolled);
    auto* ship = *owner;
    CHECK(!std::memcmp(ship->name(), "ship", 5));
    unsigned id = ship->id();
    const ShipScene scene{id};
    constexpr ComponentRef<Transform> transform{24};
    CHECK(transform.get(game, scene) == &ship->transform());
    CHECK(!ComponentRef<Transform>{25}.get(game, scene));
    auto revision = *game.membershipRevision();
    CHECK(ship->addComponent<Script>() && ship->addComponent<Sprite>() && ship->addComponent<Body2D>());
    CHECK(revision != *game.membershipRevision() && game.mayHaveComponent<Script>());
    CHECK(!ship->addComponent<Script>());
    auto marker = game.createPersistentObject("persistent");
    auto temp = game.createObject("temporary");
    CHECK(marker && temp && !game.createObject("full"));
    CHECK(game.destroyObject((*temp)->id()));
    CHECK(game.tick(dt) && Script::awake == 1 && Script::enable == 1 && Script::start == 1 && Script::update == 1);
    CHECK(game.tick(dt, false) && Script::update == 1);
    CHECK(game.advanceScripts(dt, GameInput{static_cast<unsigned short>(GameButton::Up)}) &&
          ship->getComponent<Script>()->state == 1);
    ship->setActive(false);
    CHECK(game.tick(dt) && Script::disable == 1);
    unsigned count = 0;
    game.each<Script>([&](Script&) { ++count; });
    CHECK(!count);
    ship->setActive(true);
    game.each<const Script, Sprite>([&](auto& item, const Script&, Sprite&) { if (item.id() == id) ++count; });
    CHECK(count == 1 && game.tick(dt) && Script::enable == 2 && Script::start == 1);
    CHECK(!game.tick(0) && !game.tick(-dt) && !game.tick(2));
    CHECK(game.tick(dt, true, [&]() -> Status {
        if (game.tick(dt) || game.shutdown() || game.serializeGame()) return fail("Reentrant runtime");
        return {};
    }));
    CHECK(!game.draw().cell(40, 0, 0) && !game.tick(dt) && game.draw().valid());
    constexpr MeshLayer::Vertex vertices[]{
        {Fixed(-4), {}, Fixed(1)}, {Fixed(4), {}, Fixed(1)}, {{}, {}, Fixed(-1)}};
    constexpr MeshLayer::Edge edges[]{{0, 1}, {0, 2}};
    CHECK(!game.meshes().wireframe(vertices, 2, edges, 2, 3));
    CHECK(game.meshes().wireframe(vertices, 3, edges, 2, 3));
    CHECK(game.draw().commandCount() == 40 && game.tick(dt));
    RenderFrame external;
    for (int i = 0; i < 80; ++i) CHECK(external.sprite(0, 0, 8));
    CHECK(!game.tick(dt, external) && game.tick(dt));
    Game::SystemPipeline<Last, First> systems;
    CHECK(systems.start(game) && systems.update(game, dt) && order == 2);
    ScenePhysics<2, 1> physics;
    auto* body = ship->getComponent<Body2D>();
    body->velocity[0] = Fixed(2);
    CHECK(physics.step(game) && body->position[0] == Fixed(2));
    CHECK((*marker)->addComponent<Body2D>() && !physics.step(game));
    CHECK(body->position[0] == Fixed(2));
    CHECK(game.saveGame("ONE", 12u));
    body->position[0] = Fixed(9);
    CHECK(game.saveGameAsync("ONE", 42u).get());
    unsigned score{};
    CHECK(game.loadGame("ONE", score) && score == 42);
    // Damage only the newest copy of ONE. The settings occupy pair 0.
    sram[3 * 4096 + 47] ^= 1;
    CHECK(game.loadGame("ONE", score) && score == 12);
    CHECK(game.findObject(id)->getComponent<Body2D>()->position[0] == Fixed(2));
    CHECK(!game.serializeGame("json"));
    auto bytes = game.serializeGame();
    CHECK(bytes && bytes->size() > 16 && bytes->data()[0] == 'A');
    CHECK(!game.deserializeGame({bytes->data(), bytes->size() - 1}));
    CHECK(game.destroyObject(id) && !game.findObject(id));
    CHECK(!transform.get(game, scene));
    CHECK(game.deserializeGame(*bytes) && game.findObject(id) && Script::destroy);
    CHECK(!std::memcmp(game.findObject(id)->rawName(), "ship", 5));
    Extra extension{&game, {}, id, 42};
    extension.bind();
    CHECK(game.attachSaveExtension(extension.link) && game.saveGame("EXT"));
    extension.value = 6;
    extension.reject = true;
    const auto rev = *game.sceneRevision();
    CHECK(!game.loadGame("EXT") && extension.value == 6 && *game.sceneRevision() == rev);
    extension.reject = false;
    CHECK(game.loadGame("EXT") && extension.value == 42 && *game.sceneRevision() != rev);
    CHECK(game.saveGame("LAST") && !game.saveGame("FULL"));
    const auto kept = (*marker)->id();
    CHECK(game.endGameScope() && !game.findObject(id) && game.findObject(kept));
    Scenes<Host> scenes;
    auto enter = [](Host& host) -> Status {
        auto item = host.createObject("new");
        if (!item) return fail(item.error());
        if (!(*item)->addComponent<Sprite>()) return fail("Missing sprite");
        return {};
    };
    CHECK(scenes.load(game, enter) && scenes.loaded());
    const auto previous = *game.sceneRevision();
    CHECK(!scenes.load(game, [](Host& host) -> Status {
        auto created = host.createObject("rejected");
        if (!created) return fail(created.error());
        bool visible = false;
        host.each<Sprite>([&](auto&) { visible = true; });
        if (visible) return {};
        return fail("Reject");
    }));
    CHECK(previous == *game.sceneRevision() && scenes.revision() == 1);
    CHECK(scenes.load(game, enter) && scenes.revision() == 2 && game.findObject(kept));
    Game::SystemRegistry<Observer, Counter>::Pipeline pipeline;
    CHECK(pipeline.start(game) && pipeline.update(game, dt) && pipeline.update(game, dt));
    CHECK(pipeline.resource<Observer::Resource>().total == 3);
    game.requestQuit();
    CHECK(game.shouldQuit() && game.shutdown() && game.shutdown() && !game.tick(dt));
    return 0;
}
struct Speed { int amount{2}; bool active{true}; };
struct Distance { int x; };
struct Advance {
    static constexpr void startEach(Distance& d, const Speed& speed) { d.x += speed.amount; }
    static void updateEach(float, GameInput pad, Distance& d, const Speed& speed) {
        if (pad.held(GameButton::Right) && speed.active) d.x += speed.amount;
    }
};
struct Scale {
    static constexpr auto phase = Game::Phase::Input;
    static constexpr void startEach(Speed& speed) { ++speed.amount; }
    static void updateEach(float, Speed& speed) { speed.amount *= 2; }
};
int sharedScene() {
#if ALPHA_HAS_STATIC_REFLECTION
    constexpr auto speed = project::component<Speed>(project::Field<"active">{1}, project::Field<"amount">{3});
    static_assert(project::component<Speed>(project::Field<"amount">{7}).active);
#else
    constexpr Speed speed{3};
#endif
    static constexpr auto initial = project::Plan<Advance, Scale>::bake(
        project::entity<24>(Distance{10}, speed), project::entity<7>(Distance{9}));
    static_assert(initial.matches<Distance> == 2 && initial.single<Speed>().amount == 4);
    static_assert(initial.object<24>().get<Distance>().x == 14 && initial.object<7>().get<Distance>().x == 9);
    project::Session<initial, project::Plan<Advance, Scale>> records;
    static_assert(std::is_const_v<std::remove_reference_t<decltype(records.object<7>())>>);
    static_assert(!std::is_const_v<std::remove_reference_t<decltype(records.object<24>())>>);
    static_assert(sizeof(project::Session<initial, project::Plan<>>) == 1);
    struct Pad {
        unsigned reads{};
        GameInput input() { return {static_cast<unsigned short>(++reads == 1 ? GameButton::Right : GameButton::Left)}; }
    } pad;
    CHECK(records.start(pad) && records.update(pad, dt) && records.update(pad, dt));
    CHECK(pad.reads == 2 && records.object<24>().get<Speed>().amount == 16);
    CHECK(records.object<24>().get<Distance>().x == 22 && records.object<7>().get<Distance>().x == 9);
    return 0;
}
int run() {
    if (auto e = sharedScene()) return e;
    if (auto e = actorLookup()) return e;
    if (auto e = wordArchive()) return e;
    if (auto e = test()) return e;
    auto game = Runtime::create({.frameLimit = 2, .headless = true});
    CHECK(game && !game->capabilities()->saves && !game->saveGame("NONE"));
    CHECK(game->createObject("again") && game->tick(dt) && !game->shouldQuit());
    CHECK(game->tick(dt) && game->shouldQuit());
    return 0;
}
}
extern "C" void _start() {
    register int result asm("d1") = run();
    register int syscall asm("d0") = 1;
    asm volatile("trap #0" :: "d"(result), "d"(syscall) : "memory");
    __builtin_unreachable();
}
