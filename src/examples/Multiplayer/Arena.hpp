#pragma once

#include <Alpha/Engine/NetworkCharacter.hpp>
#include <Alpha/Engine/NetworkSession.hpp>
#include <Alpha/Engine/NpcComponents.hpp>

namespace Arena {
using namespace Alpha::Engine;

constexpr unsigned players = 8;
constexpr float seconds = 1.f / 60;
namespace runner {
using namespace Animation;
constexpr Rig::Bone bones[]{{"body"}, {"foot", 0}};
constexpr Key idle[]{{0, 0}, {.7f, .04f}, {1.4f, 0}};
constexpr Key bob[]{{0, 0}, {.125f, .11f}, {.25f, 0}, {.375f, .11f}, {.5f, 0}};
constexpr Key stride[]{{0, -.18f}, {.25f, .18f}, {.5f, -.18f}};
constexpr Key tuck[]{{0, .16f}, {.5f, .30f}, {1, 0}};
constexpr Rig::Track rest[]{{0, Channel::Y, idle}};
constexpr Rig::Track run[]{{0, Channel::Y, bob}, {1, Channel::X, stride}};
constexpr Rig::Track jump[]{{1, Channel::Y, tuck}};
constexpr Rig::Clip clips[]{{"Idle", 1.4f, true, rest}, {"Walk", .5f, true, run},
                            {"Run", .5f, true, run}, {"Jump", 1, false, jump}};
constexpr Rig rig{.spatial = true, .bones = bones, .clips = clips};
}

using Physics::Collider3D;
inline const Collider3D level[]{
    Collider3D::box({0, -.5f, 0}, {11, .5f, 6}),
    Collider3D::box({-10.5f, 2, 0}, {.5f, 3, 6}), Collider3D::box({10.5f, 2, 0}, {.5f, 3, 6}),
    Collider3D::box({0, 2, -5.5f}, {11, 3, .5f}), Collider3D::box({0, 2, 5.5f}, {11, 3, .5f})
};

struct Score {
    static constexpr auto type = "Arena.Score.v1";
    unsigned id{}, points{}, cooldown{};
};

// Only visible properties leave the host. The NPC's controller, patrol
// direction, timers and the authority's object handles stay local.
struct Signal {
    static constexpr auto type = "Arena.Signal.v1";
    using Component = Signal;
    enum class Kind : unsigned char { Patrol, Plate };
    Kind kind{};
    bool active{};
#if !ALPHA_HAS_STATIC_REFLECTION
    static void members(auto& c, auto visit) { visit(c.kind, c.active); }
#endif
};

struct ObjectState {
    static constexpr auto type = "Arena.Object.v1";
    struct Pose {
        using Component = Transform;
        Vec3 position{};
#if !ALPHA_HAS_STATIC_REFLECTION
        static void members(auto& c, auto visit) { visit(c.position); }
#endif
    } pose;
    Signal signal;
};

struct Game {
    using Replication = Net::Delta<players, ObjectState, 2, 16, 4>;
    struct Input {
        static constexpr auto type = "Arena.Input.v1";
        Net::Character::Input movement{};
        bool tag{};
        unsigned view{};
    };
    struct State {
        static constexpr auto type = "Arena.State.v1";
        Net::Character::State character;
        struct Stats {
            using Component = Score;
            unsigned points{}, cooldown{};
#if !ALPHA_HAS_STATIC_REFLECTION
            static void members(auto& c, auto visit) { visit(c.points, c.cooldown); }
#endif
        } score;
    };

    Net::Character character;
    bool valid(const State& state) const {
        const auto p = state.character.pose.position;
        return std::abs(p.x) <= 10 && std::abs(p.z) <= 5 && p.y >= -.01f && p.y <= 2 &&
               state.score.cooldown <= 30 && character.valid(state.character);
    }
    bool valid(const Input& input) const { return character.valid(input.movement); }
    bool valid(const ObjectState& state) const {
        const auto p = state.pose.position;
        return std::abs(p.x) <= 10 && std::abs(p.z) <= 5 && p.y == 0 && state.signal.kind <= Signal::Kind::Plate;
    }
    bool different(const State& a, const State& b) const {
        return character.different(a.character, b.character) || a.score.points != b.score.points;
    }
    State blend(const State& a, const State& b, float alpha) const {
        return {character.blend(a.character, b.character, alpha), a.score};
    }
    auto spawn(auto& runtime, unsigned id) const -> Result<decltype(runtime.findObject(0))> {
        auto player = character.spawn(runtime, id);
        if (!player) return fail(player.error());
        (*player)->transform().position.z = float((id - 1) % players) - .5f;
        if ((*player)->transform().position.z > 4) (*player)->transform().position.z -= players;
        if (auto s = (*player)->addComponent(Score{id}); !s) {
            if (auto cleanup = runtime.destroyObject((*player)->id()); !cleanup) return fail(cleanup.error());
            return fail(s.error());
        }
        return player;
    }
    auto spawnWorld(auto& runtime, unsigned, const ObjectState& state) const -> Result<decltype(runtime.findObject(0))> {
        auto obj = runtime.createObject(state.signal.kind == Signal::Kind::Patrol ? "Patrol" : "Plate");
        if (!obj) return fail(obj.error());
        if (auto s = (*obj)->addComponent(state.signal); !s) return fail(s.error());
        (*obj)->transform().position = state.pose.position;
        return obj;
    }
    Status step(State& state, const Input& input) const {
        if (state.score.cooldown) --state.score.cooldown;
        return character.step(state.character, input.movement);
    }
};

// The host alone tracks the last 200 ms of positions. A tag uses the
// world tick shown to the player, never client-supplied positions or hits.
struct Match {
    using State = Game::State;
    using Input = Game::Input;
    using Replication = Game::Replication;
    Game game;
    Net::History<Vec3, players, 12> history;
    std::uint64_t patrol{}, plate{};

    // The world keeps running even when no clients are connected.
    Status advance(auto& runtime) {
        if (!patrol) {
            auto create = [&]() -> Status {
                auto bot = game.spawnWorld(runtime, 1, {{{-4, 0, 2}}, {Signal::Kind::Patrol}});
                if (!bot) return fail(bot.error());
                AI::Npc controller{.speed = 2, .velocity = {2, 0, 0}, .mode = AI::Npc::Mode::Patrol};
                if (auto s = (*bot)->addComponent(controller); !s) return fail(s.error());
                auto pad = game.spawnWorld(runtime, 2, {{{0, 0, 2}}, {Signal::Kind::Plate}});
                if (!pad) return fail(pad.error());
                patrol = (*bot)->id();
                plate = (*pad)->id();
                return {};
            };
            if (auto s = runtime.withObjectRollback(create); !s) return s;
        }
        auto* bot = runtime.findObject(patrol);
        auto* pad = runtime.findObject(plate);
        if (!bot || !pad) return fail("Missing arena object");
        auto& npc = *bot->template getComponent<AI::Npc>();
        auto& x = bot->transform().position.x;
        if (x >= 4 || x <= -4) npc.velocity.x = x >= 4 ? -npc.speed : npc.speed;
        x += npc.velocity.x * seconds;
        bot->template getComponent<Signal>()->active = npc.velocity.x > 0;
        pad->template getComponent<Signal>()->active = std::abs(x - pad->transform().position.x) <= .7f;
        return {};
    }

    static bool nearby(const State& player, Vec3 position) {
        const auto d = Physics::query::sub(player.character.pose.position, position);
        return Physics::query::dot(d, d) <= 8 * 8;
    }
    static bool relevant(const State& player, const auto& other) {
        return nearby(player, other.state.character.pose.position);
    }
    static float priority(const State& player, const Net::Snapshot<State, players>::Entity& other) {
        const auto d = Physics::query::sub(player.character.pose.position, other.state.character.pose.position);
        return 1.f / (1.f + Physics::query::dot(d, d));
    }
    Status world(auto& runtime, const State& player, Net::Snapshot<ObjectState, 2>& visible) const {
        auto capture = [&](unsigned id, std::uint64_t handle) -> Status {
            const auto* object = runtime.findObject(handle);
            if (!object || !nearby(player, object->transform().position)) return {};
            auto state = Net::Projection<ObjectState>::capture(*object);
            if (!state) return fail(state.error());
            if (!visible.add(id, *state)) return fail("Invalid arena object");
            return {};
        };
        if (auto s = capture(1, patrol); !s) return s;
        return capture(2, plate);
    }

    bool valid(const Input& input) const { return game.valid(input); }
    auto spawn(auto& runtime, unsigned id) const { return game.spawn(runtime, id); }
    Status step(State& state, const Input& input) const { return game.step(state, input); }
    void record(const Net::Snapshot<State, players>& frame) {
        Net::Snapshot<Vec3, players> positions{.tick = frame.tick};
        for (unsigned i = 0; i < frame.count; ++i) {
            const auto& entity = frame.entities[i];
            if (!positions.add(entity.id, entity.state.character.pose.position)) return;
        }
        history.push(positions);
    }
    void action(auto& object, const Input& input, unsigned tick) const {
        if (!input.tag) return;
        auto& score = *object.template getComponent<Score>();
        if (score.cooldown) return;
        const auto* frame = history.rewind(tick, input.view);
        if (!frame) return;
        const auto* origin = frame->find(score.id);
        if (!origin) return;
        score.cooldown = 30;
        for (unsigned i = 0; i < frame->count; ++i) {
            const auto& other = frame->entities[i];
            if (other.id == score.id) continue;
            if (Physics::query::length(Physics::query::sub(other.state, *origin)) <= 2.5f) {
                ++score.points;
                return;
            }
        }
    }
};

using Server = Net::Server<Match, players>;
using Client = Net::Client<Game, players>;

} // namespace Arena
