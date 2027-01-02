#include <Alpha/Engine/Runtime.hpp>
#include <Alpha/Engine/SceneReplication.hpp>
#include <Alpha/Engine/SceneSession.hpp>
#include <Alpha/Engine/SecureDatagram.hpp>
#include <cstdio>

namespace {
using namespace Alpha::Engine;

struct Health {
    int hp{}, local{};
#if !ALPHA_HAS_STATIC_REFLECTION
    static constexpr void networkFields(auto visit) { visit.template operator()<&Health::hp>("hp"); }
#endif
};

Status bindPrefab(Runtime& runtime, Net::SceneReplication& plan, GameObject& actor, int hp) {
    if (auto s = actor.addComponent(Health{hp, hp}); !s) return fail(s.error());
    if (auto s = actor.addComponent(NetworkIdentity{42, "Health.hp"}); !s) return fail(s.error());
    if (auto s = actor.addComponent(NetworkTransform{true, false, false}); !s) return fail(s.error());
    if (auto s = actor.addComponent(NetworkPrefab{4}); !s) return fail(s.error());
    auto components = [](auto& fields) { fields.template component<Health>("Health"); };
    if (auto s = plan.add(actor, 0, components); !s) return s;
    auto shield = runtime.createObject("Shield");
    if (!shield) return fail(shield.error());
    if (auto s = (*shield)->addComponent(Health{hp / 2, hp}); !s) return fail(s.error());
    if (auto s = (*shield)->addComponent(NetworkIdentity{43, "Health.hp"}); !s) return fail(s.error());
    if (auto s = plan.add(**shield, 0, components, 42); !s) return s;
    return plan.finalize();
}

Status simulate() {
    auto runtime = Runtime::create({.workers = 1, .headless = true});
    if (!runtime) return fail(runtime.error());
    auto server = runtime->createObject("Source");
    auto client = runtime->createObject("Replica");
    if (!server || !client) return fail("Cannot create actors");
    Net::SceneReplication source, replica;
    if (auto s = bindPrefab(*runtime, source, **server, 80); !s) return s;
    if (auto s = bindPrefab(*runtime, replica, **client, 10); !s) return s;
    if (source.schema() != replica.schema()) return fail("Mismatched replication schemas");
    auto actor = source.spawn(*runtime, 42);
    if (!actor) return fail(actor.error());
    const auto id = (*actor)->getComponent<NetworkIdentity>()->networkId;
    (*actor)->transform().position.x = 5;
    std::vector<unsigned char> snapshot(source.bytes());
    auto sync = [&]() -> Status {
        if (auto s = source.capture(*runtime, snapshot); !s) return s;
        return replica.apply(*runtime, snapshot);
    };
    if (auto s = sync(); !s) return s;
    const auto* copy = replica.find(*runtime, id);
    if (!copy) return fail("Missing replica");
    const auto& health = *copy->getComponent<Health>();
    if (health.hp != 80 || health.local != 10 || copy->transform().position.x != 5)
        return fail("Unexpected replica state");
    const auto* shield = replica.find(*runtime, id, 43);
    if (!shield || shield->getComponent<Health>()->hp != 40 || shield->getComponent<Health>()->local != 10)
        return fail("Unexpected shield state");
    const auto childId = shield->getComponent<NetworkIdentity>()->networkId;
    if (auto s = source.despawn(*runtime, id); !s) return s;
    if (auto s = sync(); !s) return s;
    if (replica.find(*runtime, id) || replica.find(*runtime, childId)) return fail("Replica still alive");
    return {};
}
}

int main() {
    if (auto s = simulate(); !s) {
        std::fprintf(stderr, "%s\n", s.error().c_str());
        return 1;
    }
    std::puts("Created and removed a replica. Replicated position and health. Local state preserved.");
}
