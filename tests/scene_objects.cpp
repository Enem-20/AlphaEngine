#include "Check.hpp"
#include "scene_scripts/Named.hpp"
#include <Alpha/Engine/detail/SceneObjects.hpp>
#include <Alpha/Engine/GameFrame.hpp>

using namespace Alpha::Engine;
using detail::SceneObjects;

namespace {

struct Health {
    static constexpr auto type = "tests.Health";
    unsigned current = 100;
    bool alive = true;
};

struct Actor {
    static constexpr auto type = "tests.Actor";
    inline static int awake{}, enable{}, start{}, disable{}, destroy{};
    int state{};
    int transient = 10;

    void Awake() { ++awake; }
    void OnEnable() { ++enable; }
    void Start() { ++start; }
    void OnDisable() { ++disable; }
    void OnDestroy() { ++destroy; }
    void Update(FixedScriptContext& self, float dt) {
        auto* life = self.getComponent<Health>();
        CHECK(life && life->alive && self.id());
        CHECK(self.host().width == 800 && self.host().height == 600);
        CHECK(self.getComponent<Transform>() == &self.transform());
        CHECK(self.getComponent<Actor>() == this);
        CHECK(!self.getComponent<Camera3D>());
        if (self.input().held(GameButton::Cross)) --life->current;
        self.transform().position.x += dt;
        ++state;
        ++transient;
    }
};

struct GuardProbe {
    static constexpr bool saveState = false;
    SceneObjects* scene;
    void Update(FixedScriptContext& self, float) {
        CHECK_ERROR(scene->destroyObject(self.id()));
        CHECK_ERROR(scene->createObject("nested"));
        CHECK_ERROR(scene->findObject(self.id())->addComponent<Health>());
        CHECK_ERROR(scene->findObject(self.id())->removeComponent<GuardProbe>());
        CHECK_ERROR(scene->shutdown());
    }
};

void lifecycle() {
    SceneObjects scene;
    GameJobs jobs;
    scene.setViewport(800, 600);
    CHECK_ERROR(scene.createObject(nullptr));
    auto* object = MUST(scene.createObject("Player"));
    const auto id = object->id();
    CHECK(id && object->name() == "Player");
    CHECK(object->active() && scene.size() == 1 && !scene.findObject(0));
    CHECK_ERROR(object->addComponent<Transform>());
    CHECK_ERROR(object->removeComponent<Transform>());
    auto* life = MUST(object->addComponent<Health>());
    CHECK_ERROR(scene.tick(-1, {}, jobs));
    MUST(scene.tick(1, {}, jobs));
    CHECK(life->current == 100 && object->transform().position.x == 0);
    auto* actor = MUST(object->addComponent(Actor{}));
    CHECK_ERROR(object->addComponent(Health{}));
    MUST(object->addComponent(GuardProbe{&scene}));
    MUST(scene.tick(1, {static_cast<unsigned short>(GameButton::Cross)}, jobs));
    CHECK(actor->state == 1 && life->current == 99 && object->transform().position.x == 1);
    CHECK(Actor::awake == 1 && Actor::enable == 1 && Actor::start == 1);
    object->setActive(false);
    MUST(scene.tick(1, {}, jobs));
    CHECK(Actor::disable == 1 && Actor::destroy == 0 && actor->state == 1);
    object->setActive(true);
    MUST(scene.tick(1, {}, jobs));
    CHECK(actor->state == 2 && Actor::enable == 2 && Actor::start == 1);
    MUST(object->removeComponent<Actor>());
    CHECK(!object->getComponent<Actor>() && Actor::disable == 2 && Actor::destroy == 1);
    CHECK_ERROR(object->removeComponent<Actor>());
    MUST(object->addComponent<Actor>());
    MUST(scene.tick(1, {}, jobs));
    MUST(scene.destroyObject(id));
    CHECK(!scene.findObject(id) && !scene.size() && Actor::disable == 3 && Actor::destroy == 2);
    auto* replacement = MUST(scene.createObject("New"));
    CHECK(replacement->id() != id && !replacement->getComponent<Health>() && !scene.findObject(id));
    CHECK_ERROR(scene.destroyObject(id));
    MUST(replacement->addComponent<Health>());
    MUST(scene.tick(1, {}, jobs));
    CHECK(replacement->transform().position.x == 0);
    MUST(replacement->addComponent<Actor>());
    MUST(scene.tick(1, {}, jobs));
    MUST(scene.shutdown());
    MUST(scene.shutdown());
    CHECK(Actor::disable == 4 && Actor::destroy == 3);
}

struct FailingTeardown {
    static constexpr auto type = "tests.FailingTeardown";
    inline static unsigned destroyed{};
    Status OnDisable() { return fail("disable failed"); }
    Status OnDestroy() {
        ++destroyed;
        return fail("destroy failed");
    }
};

void teardownDiagnostics() {
    SceneObjects scene;
    GameJobs jobs;
    detail::RuntimeAccess access;
    static unsigned errors{};
    scene.setAccess(access, [](const Status& status) noexcept {
        CHECK(!status);
        ++errors;
    });
    auto* first = MUST(scene.createObject("First"));
    auto* second = MUST(scene.createObject("Second"));
    auto firstId = first->id(), secondId = second->id();
    MUST(first->addComponent<FailingTeardown>());
    MUST(second->addComponent<FailingTeardown>());
    MUST(scene.tick(1, {}, jobs));
    MUST(scene.destroyObject(secondId));
    MUST(scene.destroyObject(firstId));
    CHECK(scene.size() == 0 && errors == 4 && FailingTeardown::destroyed == 2);
}

void namedScripts() {
    using game::OrbitMotion;
    SceneObjects scene;
    GameJobs jobs;
    auto* first = MUST(scene.createObject("First"));
    auto* second = MUST(scene.createObject("Second"));
    CHECK_ERROR(first->addBehaviour("Unrelated"));
    CHECK_ERROR(first->addBehaviour("Missing"));
    CHECK_ERROR(first->addBehaviour("OrbitMotion", nullptr));
    char argument[] = "fast";
    auto handle = MUST(first->addBehaviour("OrbitMotion", argument));
    argument[0] = 'x';
    CHECK(handle && first->getComponent<OrbitMotion>());
    CHECK_ERROR(first->addComponent<OrbitMotion>());
    CHECK_ERROR(first->addBehaviour("OrbitMotion"));
    CHECK_ERROR(second->setEnabled(handle, false));
    CHECK_ERROR(second->removeBehaviour(handle));
    MUST(scene.tick(1, {}, jobs));
    CHECK(first->getComponent<OrbitMotion>()->state == 1 && first->transform().position.x == 3);
    CHECK(OrbitMotion::awake == 1 && OrbitMotion::enable == 1 && OrbitMotion::start == 1);
    MUST(first->setEnabled(handle, false));
    MUST(scene.tick(1, {}, jobs));
    CHECK(OrbitMotion::disable == 1 && first->getComponent<OrbitMotion>()->state == 1);

    unsigned char data[1024]{};
    GameWriter out{data, sizeof(data), 1};
    MUST(scene.write(out));
    GameReader in{data, MUST(out.finish()), 1};
    auto check = in;
    MUST(scene.verify(check));
    MUST(check.finish());
    MUST(scene.read(in));
    MUST(in.finish());
    first = scene.findObject(1);
    MUST(scene.tick(1, {}, jobs));
    CHECK(first->getComponent<OrbitMotion>()->state == 1 && OrbitMotion::destroy == 1);
    MUST(first->setEnabled(handle, true));
    MUST(scene.tick(1, {}, jobs));
    CHECK(first->getComponent<OrbitMotion>()->state == 2 && first->transform().position.x == 6);
    CHECK(OrbitMotion::awake == 1 && OrbitMotion::enable == 2 && OrbitMotion::start == 1);
    MUST(first->removeBehaviour(handle));
    CHECK(!first->getComponent<OrbitMotion>() && OrbitMotion::disable == 2 && OrbitMotion::destroy == 2);
    auto replacement = MUST(first->addBehaviour("OrbitMotion"));
    CHECK(replacement != handle);
    CHECK_ERROR(first->removeBehaviour(handle));
    MUST(first->removeComponent<OrbitMotion>());
    CHECK_ERROR(first->setEnabled(replacement, true));
    MUST(first->addComponent<OrbitMotion>());
    CHECK_ERROR(first->addBehaviour("OrbitMotion"));
    MUST(scene.tick(1, {}, jobs));
    CHECK(first->getComponent<OrbitMotion>()->state == 1 && first->transform().position.x == 7);
}

void isolation() {
    SceneObjects second;
    auto* other = MUST(second.createObject("Second"));
    {
        SceneObjects first;
        auto* object = MUST(first.createObject("First"));
        auto* health = MUST(object->addComponent(Health{55}));
        CHECK(!other->getComponent<Health>());
        if constexpr (GameLimits::dynamic) {
            auto* own = MUST(other->addComponent(Health{10}));
            CHECK(own != health && own->current == 10);
            MUST(other->removeComponent<Health>());
        } else {
            CHECK_ERROR(other->addComponent<Health>());
            CHECK_ERROR(other->removeComponent<Health>());
        }
        CHECK(health->current == 55 && health == object->getComponent<Health>());
    }
    CHECK(MUST(other->addComponent<Health>())->current == 100);
}

void growth() {
    SceneObjects scene;
    auto* first = MUST(scene.createObject("First"));
    auto* life = MUST(first->addComponent<Health>());
    unsigned n = GameLimits::dynamic ? 300 : GameLimits::objects;
    for (unsigned i = 1; i < n; ++i) {
        auto* object = MUST(scene.createObject("NPC"));
        MUST(object->addComponent(Health{i}));
    }
    if (!GameLimits::dynamic) CHECK_ERROR(scene.createObject("Full"));
    CHECK(life == first->getComponent<Health>() && first == scene.findObject(1));
    unsigned count{};
    scene.each<Transform, Health>([&](Transform& t, Health& h) {
        t.position.y = float(h.current);
        ++count;
    });
    CHECK(count == n && first->transform().position.y == 100);
    MUST(first->addComponent(Rectangle{}));
    GameFrame frame;
    frame.begin();
    MUST(frame.process(scene));
    CHECK(frame.frame().count == 1);
#if ALPHA_HAS_STATIC_REFLECTION
    double number = 42;
    bool boolean{};
    CHECK(first->field("Health", nullptr, number, false));
    CHECK(first->field("Health", "current", number, true, &boolean));
    CHECK(life->current == 42);
    number = -2;
    CHECK(!first->field("Health", "current", number, true));
    number = 2.5;
    CHECK(!first->field("Health", "current", number, true));
    CHECK(first->field("Health", "alive", number, false, &boolean) && boolean && number == 1);
    CHECK(!first->field("Health", "current", number, true, &boolean));
    CHECK(!first->field("Health", "other", number, false));
    CHECK(!first->field("Other", nullptr, number, false));
#endif
}

void sparsePages() {
    if constexpr (!GameLimits::dynamic) return;
    unsigned char data[16384]{};
    GameWriter out{data, sizeof(data), 5};
    {
        SceneObjects scene;
        for (unsigned i = 0; i < 132; ++i) MUST(scene.createObject("Object"));
        auto* last = MUST(scene.findObject(132)->addComponent(Health{90}));
        CHECK(!scene.findObject(65)->getComponent<Health>());
        MUST(scene.findObject(1)->addComponent(Health{10}));
        CHECK(scene.findObject(132)->getComponent<Health>() == last);
        MUST(scene.write(out));
    }
    GameReader in{data, MUST(out.finish()), 5};
    SceneObjects restored;
    MUST(restored.read(in));
    MUST(in.finish());
    CHECK(restored.findObject(1)->getComponent<Health>()->current == 10);
    CHECK(restored.findObject(132)->getComponent<Health>()->current == 90);
    CHECK(!restored.findObject(65)->getComponent<Health>());
    MUST(restored.findObject(65)->addComponent(Health{30}));
    CHECK(restored.findObject(65)->getComponent<Health>()->current == 30);
}

void restore() {
    unsigned char data[1024]{};
    GameWriter out{data, sizeof(data), 5};
    {
        SceneObjects scene;
        auto* object = MUST(scene.createObject("Saved"));
        MUST(object->addComponent(Health{40, true}));
        MUST(object->addComponent(Actor{20, 50}));
        auto* extra = MUST(scene.createObject("Removed"));
        auto* hidden = MUST(scene.createObject("Hidden"));
        hidden->setActive(false);
        MUST(scene.destroyObject(extra->id()));
        MUST(scene.write(out));
    }
    auto size = MUST(out.finish());
    GameReader in{data, size, 5};
    SceneObjects scene;
    auto verification = in;
    detail::SceneOwners owners;
    MUST(scene.verify(verification, &owners));
    CHECK(owners.contains(1) && owners.contains(3) && !owners.contains(0) && !owners.contains(2));
    CHECK(!owners.contains(1 + detail::ObjectStorage::stride) && !owners.contains(~0u));
    MUST(verification.finish());
    CHECK(!scene.size());
    MUST(scene.read(in));
    MUST(in.finish());
    auto* saved = scene.findObject(1);
    CHECK(saved && saved->name() == "Saved");
    CHECK(scene.size() == 2 && !scene.findObject(2) && !scene.findObject(3)->active());
    CHECK(saved->getComponent<Actor>()->state == 20 && saved->getComponent<Actor>()->transient == 10);
    CHECK(saved->getComponent<Health>()->current == 40);
    CHECK(MUST(scene.createObject("Reused"))->id() != 2);
    data[size-1] ^= 1;
    GameReader damaged{data, size, 5};
    CHECK_ERROR(scene.read(damaged));
    CHECK(scene.size() == 3 && scene.findObject(1) == saved);
    GameWriter bad{data, sizeof(data), 5};
    MUST(bad.write(1u, 1u, false, 1u, fixed_detail::name<Health>(), fixedSchema<Health>(), 1u, 0u, Health{}));
    GameReader missing{data, MUST(bad.finish()), 5};
    CHECK_ERROR(scene.read(missing));
    CHECK(scene.size() == 3 && saved->getComponent<Health>()->current == 40);
}

void mesh() {
    SceneObjects scene;
    GameMeshRenderer renderer;
    auto* object = MUST(scene.createObject("Mesh"));
    CHECK(!scene.hasMeshes());
    MUST(object->addComponent(GameMesh<3, 3>{{{-1,-1,0}, {1,-1,0}, {0,1,0}}, {0,1,2}}));
    CHECK(scene.hasMeshes());
    MUST(renderer.begin(320, 240));
    MUST(scene.drawMeshes(renderer));
    CHECK(renderer.size() == 1);
    object->setActive(false);
    MUST(renderer.begin(320, 240));
    MUST(scene.drawMeshes(renderer));
    CHECK(!renderer.size());
}

}

int main() {
    lifecycle();
    teardownDiagnostics();
    namedScripts();
    isolation();
    growth();
    sparsePages();
    restore();
    mesh();
}
