#include "../../Check.hpp"
#include <Scenes.hpp>

using namespace Alpha::Engine;
using namespace Alpha::Engine::Physics;

int main(int, char** argv) {
    auto game = MUST(Runtime::create({.workers=1, .silent=true, .headless=true}, argv[0]));
    Gameplay::Scenes scenes;
    MUST(scenes.start(game));
    auto object = [&](unsigned i) { return scenes.object(game, i); };
    auto body = [&](unsigned i) { return object(i)->getComponent<RigidBody3D>(); };
    auto car = [&] { return object(1)->getComponent<Vehicle3D>(); };
    auto wheel = [&] { return object(2)->getComponent<VehicleWheel3D>(); };
    auto actor = [&] { return object(4)->getComponent<Ragdoll3D>(); };
    auto hand = [&] { return object(5)->getComponent<RagdollBone3D>(); };
    auto crate = [&] { return object(7)->getComponent<Destructible3D>(); };
    constexpr float step = 1.f / 60;
    unsigned calls{};
    auto simulate = [&](float dt) {
        auto result = scenes.simulate(game, dt, [&](float) { ++calls; }, step);
        scenes.sync(game);
        return result;
    };
    CHECK(car() && wheel() && actor() && hand() && crate());
    CHECK(!object(8)->active() && !object(9)->active());
    CHECK(car()->input.throttle == 1 && wheel()->connected == 72 && hand()->joint.connected == 23);
    CHECK(crate()->damage(15, {-5, 2, 0}));
    MUST(simulate(step / 2));
    CHECK(!calls && !wheel()->grounded && crate()->integrity == 75);
    MUST(simulate(step / 2));
    CHECK(calls == 1 && wheel()->grounded && body(1)->vz < 0);
    CHECK(body(4)->fixed && body(5)->fixed && body(6)->fixed);
    CHECK(crate()->integrity == 60 && !crate()->pendingDamage);
    car()->input.steering = .2f;
    CHECK(actor()->trigger({1, 0, 0}, 300, {0, -3, 0}));
    CHECK(!actor()->trigger());
    CHECK(crate()->damage(25, {-5, 2, 0}, {0, 1, 0}) && crate()->damage(35, {-5, 2, 0}, {0, 2, 0}));
    auto pending = MUST(game.serializeGame());
    auto check = [&] {
        CHECK(actor()->pending && !actor()->released && crate()->pendingDamage == 60);
        MUST(simulate(step));
        CHECK(actor()->released && !actor()->pending);
        CHECK(!body(4)->fixed && !body(5)->fixed && !body(6)->fixed);
        CHECK(body(5)->vy < body(4)->vy && body(4)->vx > 0);
        CHECK(!object(7)->active() && crate()->broken() && object(8)->active() && object(9)->active());
        CHECK(!body(8)->fixed && body(8)->vx < 0 && body(9)->vx > 0 && body(8)->vy > 0);
        CHECK(object(8)->transform().position.x < -6 && object(9)->transform().position.x > -4);
        CHECK(wheel()->turn < 0 && wheel()->spin != 0);
        Transform expected;
        wheel()->place(object(1)->transform(), expected);
        CHECK(query::length(query::sub(expected.position, object(2)->transform().position)) < .00001f);
    };
    check();
    auto released = MUST(game.serializeGame());
    CHECK_ERROR(game.deserializeGame(pending.substr(0, pending.size() - 1)));
    CHECK(MUST(game.serializeGame()) == released);
    MUST(simulate(2 * step));
    CHECK(calls == 4 && !actor()->trigger() && !crate()->damage(1, {}));
    const auto spin = wheel()->spin;
    MUST(game.deserializeGame(pending));
    check();
    CHECK(MUST(game.serializeGame()) == released);
    MUST(game.deserializeGame(released));
    CHECK(actor()->released && crate()->broken() && object(8)->active());
    MUST(simulate(2 * step));
    CHECK(wheel()->spin == spin && object(8)->active() && !object(7)->active());

    // A cycle cannot partially release the rig or consume a pending command.
    MUST(game.deserializeGame(pending));
    object(6)->getComponent<RagdollBone3D>()->joint.connected = 300;
    CHECK_ERROR(simulate(step));
    CHECK(actor()->pending && body(4)->fixed && body(5)->fixed && body(6)->fixed);
    object(6)->getComponent<RagdollBone3D>()->joint.connected = 15;
    MUST(simulate(step));
    CHECK(actor()->released);

    // A partially streamed group waits for its last member. The pending
    // damage must be applied exactly once when the group becomes complete.
    MUST(game.deserializeGame(pending));
    auto* right = object(9)->getComponent<FracturePiece3D>();
    right->connected = 1000;
    MUST(simulate(step));
    CHECK(crate()->pendingDamage == 60 && object(7)->active() && !object(8)->active());
    right->connected = 500;
    MUST(simulate(step));
    CHECK(!object(7)->active() && object(8)->active() && object(9)->active() && !crate()->pendingDamage);
    actor()->recover();
    MUST(simulate(step));
    CHECK(!actor()->released && !actor()->pending && body(4)->fixed && body(5)->fixed && body(6)->fixed);
}
