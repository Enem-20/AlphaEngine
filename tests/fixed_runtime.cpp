#include "Check.hpp"
#include <Alpha/Engine/Frame.hpp>
#include <Alpha/Engine/InlineJobs.hpp>
#include <Alpha/Engine/Jobs.hpp>
#include <Alpha/Engine/detail/TypedScene.hpp>
using namespace Alpha::Engine;

namespace {
template<unsigned Capacity, class... T>
using Scene = detail::TypedScene<detail::ScenePolicy<Capacity, false, Capacity>, T...>;

int destroyed{};
struct Speed { int x; };
struct Animation {
    int state{};
    unsigned starts{}, enables{}, disables{}, awake{};
    void Awake() { ++awake; }
    void Start() { ++starts; }
    void OnEnable() { ++enables; }
    void OnDisable() { ++disables; }
    void OnDestroy() { ++destroyed; }
    Status Update(FixedScriptContext& ctx, float dt) {
        auto* speed = ctx.getComponent<Speed>();
        if (!speed) return fail("Missing speed");
        CHECK(&ctx.transform() == ctx.getComponent<Transform>() && ctx.id());
        CHECK(ctx.getComponent<Animation>() == this);
        ctx.transform().position.x += speed->x * dt;
        if (ctx.input().held(GameButton::Right)) ++state;
        return {};
    }
};
struct Ordinary { int Start{}; };
static_assert(!FixedScript<Ordinary> && FixedScript<Animation>);

struct Generic {
    unsigned state{};
    void Update(auto& context, float) { state = context.id(); }
};
static_assert(FixedScript<Generic>);

#if ALPHA_HAS_STATIC_REFLECTION
class Private {
    unsigned state{}, calls{};
    void Awake() { ++calls; }
    void OnEnable() { ++calls; }
    void Start(const FixedScriptContext&) { ++calls; }
    void Update(float) { state = 99; }
    Status Update(FixedScriptContext& context, float dt) & {
        if (!dt) return fail("Zero delta");
        state += context.id();
        return {};
    }
    void OnDisable() { ++calls; }
    void OnDestroy() { ++calls; }
public:
    unsigned ticks() const { return state; }
    unsigned events() const { return calls; }
};
class Temporary {
    [[=transient]] int state{};
    void Update(float) { ++state; }
public:
    int ticks() const { return state; }
};
class Reset {
    int state{};
    void Update(float) { ++state; }
public:
    static constexpr bool saveState = false;
    int ticks() const { return state; }
};
class Whole {
    unsigned state{}, extra{};
    [[=transient]] unsigned cache{};
    void Update(float) { ++state; extra += 3; ++cache; }
public:
    static constexpr bool saveState = true;
    bool restored() const { return state == 1 && extra == 3 && !cache; }
};
static_assert(FixedScript<Private> && FixedScript<Temporary> && FixedScript<Reset> && FixedScript<Whole>);

void privateScripts() {
    Scene<1, Private, Temporary, Reset, Whole> game;
    InlineJobs jobs;
    auto* object = MUST(game.createObject());
    auto* script = object->addComponent<Private>();
    auto* temporary = object->addComponent<Temporary>();
    auto* reset = object->addComponent<Reset>();
    CHECK(script && temporary && reset && object->addComponent<Whole>());
    CHECK_ERROR(game.tick(0, {}, jobs));
    MUST(game.tick(1, {}, jobs));
    CHECK(script->events() == 3 && script->ticks() == 1 && temporary->ticks() == 1 && reset->ticks() == 1);
    const auto id = object->id();
    unsigned char bytes[128];
    auto size = MUST(game.saveGame(bytes, sizeof(bytes)));
    MUST(game.shutdown());
    CHECK(script->events() == 5);
    MUST(game.loadGame(bytes, size));
    object = game.findObject(id);
    CHECK(object);
    script = object->getComponent<Private>();
    CHECK(script->ticks() == 1 && script->events() == 0);
    CHECK(object->getComponent<Temporary>()->ticks() == 0 && object->getComponent<Reset>()->ticks() == 0);
    CHECK(object->getComponent<Whole>()->restored());
    MUST(game.tick(1, {}, jobs));
    CHECK(script->ticks() == 2 && script->events() == 3);
}
#endif
}

int main() {
#if ALPHA_HAS_STATIC_REFLECTION
    privateScripts();
#endif
    Scene<3, Speed, Animation, Rectangle> game;
    InlineJobs serial;
    Scene<1, Generic> generic;
    auto* entity = MUST(generic.createObject());
    auto* genericScript = entity->addComponent<Generic>();
    MUST(generic.tick(0, {}, serial));
    CHECK(genericScript && genericScript->state == entity->id());
    auto* object = MUST(game.createObject());
    auto* script = object->addComponent(Animation{});
    CHECK(object->addComponent(Rectangle{10, 20, 255, 120, 0}));
    CHECK_ERROR(game.tick(.5f, {}, serial));
    CHECK(script->starts == 1 && script->enables == 1);
    CHECK(object->addComponent(Speed{6}));
    auto jobs = MUST(Jobs::create(2));
    MUST(game.tick(.5f, {unsigned(GameButton::Right)}, jobs));
    CHECK(script->state == 1 && script->starts == 1 && script->awake == 1);
    CHECK(object->getComponent<Transform>()->position.x == 3);
    DrawCommand commands[1];
    FrameEncoder encoder(commands, 1);
    encoder.begin();
    MUST(encoder.process(game.scene()));
    CHECK(commands[0].points[0].x == -2 && commands[0].color == 0xff7800);
    CHECK(!encoder.fill(1, 1, 1, 1, 0));
    object->setActive(false);
    MUST(game.tick(.5f, {}, serial));
    CHECK(script->disables == 1);
    encoder.begin();
    MUST(encoder.process(game.scene()));
    CHECK(encoder.frame().count == 0);
    commands[0].w = commands[0].h = 10;
    commands[0].surface.page = 3;
    commands[0].mapping.mapped = true;
    CHECK(!encoder.fill(32767, 0, 1, 1, 0));
    CHECK(encoder.fill(-2, 3, 4, 5, 0xff00));
    CHECK(encoder.frame().count == 1 && commands[0].color == 0xff00);
    CHECK(commands[0].points[0].x == -2 && commands[0].points[2].y == 8);
    CHECK(!commands[0].textured() && !commands[0].h && !commands[0].surface.page && !commands[0].mapping.mapped);
    object->setActive(true);
    MUST(game.tick(.5f, {}, serial));
    CHECK(script->enables == 2 && script->starts == 1);
    const auto id = object->id();
    unsigned char storage[512];
    auto size = MUST(game.saveGame(storage, sizeof(storage)));
    MUST(game.destroyObject(id));
    CHECK(!game.findObject(id) && destroyed == 1);
    CHECK_ERROR(game.loadGame(storage, size - 1));
    CHECK(game.scene().size() == 0);
    MUST(game.loadGame(storage, size));
    object = game.findObject(id);
    script = object->getComponent<Animation>();
    CHECK(script->state == 1 && script->starts == 0);
    MUST(game.tick(0, {}, serial));
    MUST(game.shutdown());
    CHECK(destroyed == 2 && script->starts == 1);
    int total = 0;
    MUST(serial.parallelForRanges(19, [&](auto first, auto end){ total += end - first; }, 5));
    CHECK(total == 19 && serial.workerCount() == 1 && serial.lastDispatch().grain == 5);
    CHECK_ERROR(serial.parallelFor(3, [](auto){}, 0));
    CHECK_ERROR(serial.invokeAll([]{return Status(fail("fail"));}, [&]{++total;}));
    CHECK(total == 20);
}
