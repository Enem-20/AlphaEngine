#pragma once

#if !ALPHA_PS1 && !ALPHA_MEGADRIVE
#include <Alpha/Engine/GameObject.hpp>
#include <Alpha/Engine/NetworkComponents.hpp>
#include <Alpha/Engine/NetworkMetrics.hpp>
#include <Alpha/Engine/Replication.hpp>
#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <memory>
#include <utility>
#include <vector>

namespace Alpha::Engine::Net {

// A lane contains the oldest pending inputs of one actor. The server
// supplies the owner, tick duration and speed, never the sending client.
struct SceneCommands {
    static constexpr auto type = "Alpha.Net.SceneCommands.v2";
    static constexpr unsigned capacity = 16;
    struct Axis {
        static constexpr auto type = "Alpha.Net.SceneAxis.v1";
        std::int8_t x{}, y{}, z{};
        constexpr bool valid() const { return x * x + y * y + z * z <= 127 * 127; }
        bool operator==(const Axis&) const = default;
    };
    unsigned first{}, count{};
    std::array<Axis, capacity> inputs{};
    unsigned networkId{};
};

// One sequence per player keeps all owned objects on the same tick. Each
// object may join midway through a batch, or disappear before an ack.
struct SceneInputs {
    static constexpr unsigned maxActors = NetworkSession::maxBytes / (3 * sizeof(float));
    unsigned first{}, count{};
    std::vector<SceneCommands> actors;
};

// Called on the server, locally, and when replaying input. Only modify
// replicated fields and avoid external effects (sound, spawning, scoring).
using PredictionStep = Status (*)(GameObject&, Vec3 direction, float speed, float dt);

class ScenePrediction {
    using Axis = SceneCommands::Axis;
    using Id = decltype(std::declval<GameObject&>().id());
    static constexpr unsigned players = 8, history = 64;
    static constexpr Axis absent{-128, 0, 0};

    // Use the same rounded displacement for live input, authority and
    // replay. A fused multiply-add would round once instead of twice.
    static float scaled(float distance, std::int8_t value) {
#if defined(__GNUC__) && __GNUC__ >= 12 && !defined(__clang__)
        return __builtin_assoc_barrier(distance * value);
#else
        volatile float step = distance * value;
        return step;
#endif
    }
    static Vec3 offset(float distance, Axis axis) {
        return {scaled(distance, axis.x), scaled(distance, axis.y), scaled(distance, axis.z)};
    }

    struct Definition {
        unsigned networkId{}, player{};
        float speed{};
        bool dynamic{};
    };
    struct Actor {
        Id id{};
        unsigned networkId{};
        float speed{};
        bool dynamic{};
        Axis input{};
        Vec3 previous{};
        unsigned pending{};
        bool predicted{};
        std::uint8_t held{};
        unsigned cachedRate{};
        float distance{};
        // Keep the hot actor fields together. The server uses the first
        // 16 slots, while the client retains all 64 inputs for replay.
        std::array<Axis, history> queue{};

        void set(Axis direction) {
            if (input != direction) {
                input = direction;
                held = 0;
            }
        }
        float stride(unsigned rate) {
            if (cachedRate != rate) {
                distance = speed / (127.f * rate);
                cachedRate = rate;
            }
            return distance;
        }
    };
    struct Group {
        std::vector<Actor> actors;
        unsigned ack{}, buffered{};
        bool dynamic{};

        Actor* find(unsigned id) {
            auto it = std::ranges::lower_bound(actors, id, {}, &Actor::networkId);
            return it != actors.end() && it->networkId == id ? &*it : nullptr;
        }
    };
    struct State {
        std::vector<Definition> definitions;
        std::array<Group, players> groups{};
        std::uint64_t version{};
        unsigned owner{}, ack{}, next{}, tag{};
        Axis input{};
        PredictionStep simulate{};
        bool dynamic{};

        Actor* find(unsigned networkId) {
            for (auto& group : groups) if (auto* actor = group.find(networkId)) return actor;
            return nullptr;
        }
    };
    std::unique_ptr<State> state_;

    static constexpr bool finite(float value) {
        return (std::bit_cast<std::uint32_t>(value) & 0x7f800000u) != 0x7f800000u;
    }
    static constexpr bool validPlayer(unsigned player) { return player >= 1 && player <= players; }
    static constexpr bool validRate(unsigned rate) { return rate >= 1 && rate <= 120; }

    static bool encode(Vec3 direction, Axis& out) {
        auto axis = [](float x) { return finite(x) && x >= -1 && x <= 1; };
        const auto [x, y, z] = direction;
        if (!axis(x) || !axis(y) || !axis(z)) return false;
        const float squared = x * x + y * y + z * z;
        const float scale = squared > 1 ? 127.f / std::sqrt(squared) : 127.f;
        out = {std::int8_t(x * scale), std::int8_t(y * scale), std::int8_t(z * scale)};
        return true;
    }

    static bool translate(Vec3& p, Vec3 delta) {
        const Vec3 next{p.x + delta.x, p.y + delta.y, p.z + delta.z};
        if (!finite(next.x) || !finite(next.y) || !finite(next.z)) return false;
        p = next;
        return true;
    }
    static bool translate(Vec3& p, Axis input, float distance) {
        return translate(p, offset(distance, input));
    }

    [[nodiscard]] Status custom(GameObject& target, const Actor& actor, Axis input, unsigned rate) const {
        const Vec3 direction{input.x / 127.f, input.y / 127.f, input.z / 127.f};
        if (auto s = state_->simulate(target, direction, actor.speed, 1.f / rate); !s) return s;
        const auto& p = target.transform().position;
        if (!finite(p.x) || !finite(p.y) || !finite(p.z)) return fail("Invalid simulated position");
        return {};
    }

    bool accept(unsigned player, unsigned first, unsigned count, std::span<const SceneCommands> lanes) {
        if (!validPlayer(player) || count > SceneCommands::capacity) return false;
        if (!count) return lanes.empty();
        if (!state_ || lanes.size() > SceneInputs::maxActors) return false;
        auto& group = state_->groups[player - 1];
        const unsigned skip = group.ack + 1 - first;
        if (skip > history) return false;
        // The usual one-lane packet needs neither searches nor a merge.
        if (group.actors.size() == 1 && lanes.size() == 1 &&
            group.actors.front().networkId == lanes.front().networkId && lanes.front().count == count) {
            const auto& lane = lanes.front();
            if (lane.first != first) return false;
            auto& queue = group.actors.front().queue;
            // The overlap was validated when first queued. Validate only
            // new input and compare repeats against the original commands.
            unsigned i{};
            for (; i < count && i < skip; ++i) if (!lane.inputs[i].valid()) return false;
            for (; i < count && i < skip + group.buffered; ++i)
                if (queue[(first - 1 + i) % SceneCommands::capacity] != lane.inputs[i]) return false;
            for (; i < count; ++i) {
                if (!lane.inputs[i].valid()) return false;
                queue[(first - 1 + i) % SceneCommands::capacity] = lane.inputs[i];
            }
            if (count > skip + group.buffered) group.buffered = count - skip;
            return true;
        }
        if (!group.dynamic && (lanes.empty() || lanes.size() != group.actors.size())) return false;
        unsigned previous{};
        for (const auto& lane : lanes) {
            if (lane.networkId <= previous || !lane.count || lane.count > count ||
                lane.first - first != count - lane.count) return false;
            previous = lane.networkId;
            for (unsigned i = 0; i < lane.count; ++i) if (!lane.inputs[i].valid()) return false;
            // A late request for a retired generation is harmless. An
            // existing actor owned by another player must never be accepted.
            if (!group.find(lane.networkId) && (!group.dynamic || state_->find(lane.networkId))) return false;
        }
        if (skip >= count) return true;
        // Check every overlap before committing any new inputs. A resend
        // cannot change a previously queued command or its target.
        auto visit = [&](unsigned from, unsigned to, auto operation) {
            auto it = lanes.begin();
            for (auto& actor : group.actors) {
                while (it != lanes.end() && it->networkId < actor.networkId) ++it;
                const bool present = it != lanes.end() && it->networkId == actor.networkId;
                const unsigned offset = present ? count - it->count : count;
                for (unsigned i = from; i < to; ++i) {
                    auto& item = actor.queue[(first - 1 + i) % SceneCommands::capacity];
                    if (!operation(item, i < offset ? absent : it->inputs[i - offset])) return false;
                }
            }
            return true;
        };
        if (group.buffered && !visit(skip, std::min(count, skip + group.buffered),
                                    [](Axis old, Axis next) { return old == next; })) return false;
        if (skip + group.buffered < count) {
            visit(skip + group.buffered, count, [](Axis& dst, Axis input) { dst = input; return true; });
            group.buffered = count - skip;
        }
        return true;
    }

    [[nodiscard]] Status sample(auto& runtime, unsigned player, unsigned rate, Metrics& metrics) {
        if (!validRate(rate)) return fail("Invalid prediction rate");
        metrics.pending = 0;
        if (!player || !state_) return {};
        if (player != state_->owner) return fail("Expected a server-assigned prediction player");
        auto& group = state_->groups[player - 1];
        if (!group.actors.empty() && state_->next - state_->ack < history) {
            for (auto& actor : group.actors) {
                auto* target = runtime.findObject(actor.id);
                if (!target) return fail("Missing predicted actor");
                if (state_->simulate) {
                    if (auto s = custom(*target, actor, actor.input, rate); !s) return s;
                    actor.previous = target->transform().position;
                } else {
                    auto& position = target->transform().position;
                    if (!translate(position, actor.input, actor.stride(rate)))
                        return fail("Invalid predicted position");
                    actor.previous = position;
                }
                actor.queue[state_->next % history] = actor.input;
                if (actor.held < history) ++actor.held;
                ++actor.pending;
            }
            ++state_->next;
        }
        metrics.pending = state_->next - state_->ack;
        return {};
    }

    void emit(const Actor& actor, unsigned count, SceneCommands& out) const {
        const auto skipped = state_->next - state_->ack - actor.pending;
        out.first = state_->ack + 1 + skipped;
        out.networkId = actor.networkId;
        out.count = skipped < count ? count - skipped : 0;
        const unsigned start = (out.first - 1) % history;
        const unsigned contiguous = std::min(out.count, history - start);
        std::copy_n(actor.queue.begin() + start, contiguous, out.inputs.begin());
        if (contiguous < out.count)
            std::copy_n(actor.queue.begin(), out.count - contiguous, out.inputs.begin() + contiguous);
    }

public:
    bool enabled() const { return state_ && !state_->definitions.empty(); }

    [[nodiscard]] Status simulator(unsigned schemaTag, PredictionStep simulate) {
        if (bool(schemaTag) != bool(simulate)) return fail("Prediction callback requires a nonzero schema tag");
        if (!state_ && !simulate) return {};
        if (!state_) state_ = std::make_unique<State>();
        state_->simulate = simulate;
        state_->tag = schemaTag;
        return {};
    }

    [[nodiscard]] Status add(GameObject& object, unsigned sourceId, unsigned parentTemplateId = 0) {
        const auto* config = object.getComponent<NetworkPrediction>();
        if (!config) return {};
        const auto* identity = object.getComponent<NetworkIdentity>();
        const auto* pose = object.getComponent<NetworkTransform>();
        if (!identity || !pose || !pose->position)
            return fail("NetworkPrediction requires NetworkIdentity and NetworkTransform.position");
        const unsigned id = identity->networkId ? identity->networkId : sourceId;
        if (!object.id() || !id || !finite(config->speed) || !config->valid())
            return fail("Invalid NetworkPrediction player, speed or identity");
        if (!state_) state_ = std::make_unique<State>();
        const bool dynamic = parentTemplateId || object.getComponent<NetworkPrefab>();
        auto& defs = state_->definitions;
        auto it = std::ranges::lower_bound(defs, id, {}, &Definition::networkId);
        if (it != defs.end() && it->networkId == id) return fail("Duplicate prediction identity");
        defs.insert(it, {id, config->player, config->speed, dynamic});
        auto& group = state_->groups[config->player - 1];
        if (dynamic) {
            state_->dynamic = group.dynamic = true;
        } else {
            auto pos = std::ranges::lower_bound(group.actors, id, {}, &Actor::networkId);
            group.actors.insert(pos, Actor{object.id(), id, config->speed});
        }
        return {};
    }

    // Bind the latest generations after a lifecycle change. Unchanged
    // actors keep their histories. No scan or allocation on unchanged ticks.
    [[nodiscard]] Status sync(const auto& plan) {
        if (!state_ || !state_->dynamic || state_->version == plan.replicaVersion()) return {};
        std::array<std::vector<Actor>, players> next;
        for (unsigned i = 0; i < players; ++i) {
            auto& group = state_->groups[i];
            if (group.dynamic)
                for (const auto& actor : group.actors) if (!actor.dynamic) next[i].push_back(actor);
        }
        const auto& defs = state_->definitions;
        plan.eachReplica([&](unsigned prefabId, unsigned networkId, Id objectId) {
            auto it = std::ranges::lower_bound(defs, prefabId, {}, &Definition::networkId);
            if (it == defs.end() || it->networkId != prefabId || !it->dynamic) return;
            const auto index = it->player - 1;
            auto& group = state_->groups[index];
            if (auto* old = group.find(networkId); old && old->id == objectId) next[index].push_back(*old);
            else {
                auto& actor = next[index].emplace_back(objectId, networkId, it->speed, true, state_->input);
                // Outstanding inputs predate this actor, even if the slot
                // was reused immediately by the same player.
                if (group.buffered) std::ranges::fill(actor.queue, absent);
            }
        });
        for (unsigned i = 0; i < players; ++i) {
            if (!state_->groups[i].dynamic) continue;
            auto& actors = next[i];
            if (actors.size() > SceneInputs::maxActors) return fail("Prediction exceeds scene budget");
            std::ranges::sort(actors, {}, &Actor::networkId);
            state_->groups[i].actors.swap(actors);
        }
        state_->version = plan.replicaVersion();
        return {};
    }

    std::uint64_t schema(std::uint64_t base, unsigned rate) const {
        if (!enabled()) return base;
        auto append = [&](unsigned value) {
            for (unsigned shift = 0; shift < 32; shift += 8)
                base = (base ^ ((value >> shift) & 0xffu)) * 1099511628211ull;
        };
        append(fixedSchema<SceneCommands>());
        append(rate);
        append(state_->tag);
        for (const auto& actor : state_->definitions) {
            append(actor.networkId);
            append(actor.player);
            append(actor.dynamic);
            append(std::bit_cast<std::uint32_t>(actor.speed));
        }
        return base ? base : 1;
    }

    // A broadcast sets the held input of all owned actors. Later addressed
    // input overrides one actor until the next broadcast or addressed call.
    [[nodiscard]] Status input(Vec3 direction) {
        Axis value;
        if (!encode(direction, value)) return fail("Network input axes must be in [-1, 1]");
        if (!state_) return {};
        state_->input = value;
        if (state_->owner) {
            for (auto& actor : state_->groups[state_->owner - 1].actors) actor.set(value);
        } else {
            for (auto& group : state_->groups)
                for (auto& actor : group.actors) actor.set(value);
        }
        return {};
    }
    [[nodiscard]] Status input(unsigned networkId, Vec3 direction) {
        Axis value;
        if (!encode(direction, value)) return fail("Network input axes must be in [-1, 1]");
        if (!state_ || !networkId) return fail("Unknown prediction actor");
        auto* actor = state_->owner ? state_->groups[state_->owner - 1].find(networkId) : state_->find(networkId);
        if (!actor) return fail("Unknown prediction actor or wrong owner");
        actor->set(value);
        return {};
    }

    void reset(unsigned player) {
        if (!state_) return;
        auto resetGroup = [](Group& group) { group.ack = group.buffered = 0; };
        if (validPlayer(player)) resetGroup(state_->groups[player - 1]);
        if (!player) for (auto& group : state_->groups) resetGroup(group);
        if (!player || player == state_->owner) {
            if (state_->owner)
                for (auto& actor : state_->groups[state_->owner - 1].actors) {
                    actor.pending = 0;
                    actor.predicted = false;
                    actor.set(state_->input);
                }
            state_->owner = state_->ack = state_->next = 0;
        }
    }

    bool accept(unsigned player, const SceneCommands& lane) {
        return accept(player, lane.first, lane.count, {&lane, unsigned(lane.count != 0)});
    }
    bool accept(unsigned player, const SceneInputs& batch) {
        return accept(player, batch.first, batch.count, batch.actors);
    }

#if ALPHA_PLAY_MODULE
    // Player one on a listen server has no peer, queue or acknowledgments.
    // It uses the same quantization and authoritative simulation as a peer.
    [[nodiscard]] Status hostInput(Vec3 direction) {
        Axis value;
        if (!encode(direction, value)) return fail("Network input axes must be in [-1, 1]");
        if (state_) state_->input = value;
        return {};
    }
    [[nodiscard]] Status stepHost(auto& runtime, unsigned rate) {
        if (!validRate(rate)) return fail("Invalid prediction rate");
        if (!state_) return {};
        for (auto& actor : state_->groups.front().actors) {
            auto* target = runtime.findObject(actor.id);
            if (!target) return fail("Missing host prediction actor");
            if (state_->simulate) {
                if (auto s = custom(*target, actor, state_->input, rate); !s) return s;
            } else if (!translate(target->transform().position, state_->input, actor.stride(rate)))
                return fail("Invalid host prediction position");
        }
        return {};
    }
#endif

    [[nodiscard]] Status step(auto& runtime, unsigned player, unsigned rate, unsigned& ack) {
        if (!validPlayer(player) || !validRate(rate)) return fail("Invalid prediction player or rate");
        ack = 0;
        if (!state_) return {};
        auto& group = state_->groups[player - 1];
        if (group.buffered) {
            for (auto& actor : group.actors) {
                const auto input = actor.queue[group.ack % SceneCommands::capacity];
                if (input == absent) continue;
                auto* target = runtime.findObject(actor.id);
                if (!target) return fail("Missing authoritative prediction actor");
                if (state_->simulate) {
                    if (auto s = custom(*target, actor, input, rate); !s) return s;
                } else if (!translate(target->transform().position, input, actor.stride(rate)))
                    return fail("Invalid authoritative position");
            }
            ++group.ack;
            --group.buffered;
        }
        ack = group.ack;
        return {};
    }

    bool accepts(unsigned player, unsigned ack) const {
        if (!validPlayer(player)) return false;
        if (!state_) return !ack;
        if (state_->owner && state_->owner != player) return false;
        return ack - state_->ack <= state_->next - state_->ack;
    }

    [[nodiscard]] Status reconcile(auto& runtime, unsigned player, unsigned ack, unsigned rate, Metrics& metrics) {
        if (!accepts(player, ack) || !validRate(rate)) return fail("Invalid prediction acknowledgment");
        metrics.pending = 0;
        if (!state_) return {};
        auto& group = state_->groups[player - 1];
        const unsigned pending = state_->next - ack;
        // The caller has applied the authoritative snapshot, including the
        // game's reflected state. Replay in exactly the server's tick order.
        if (state_->simulate) for (unsigned remaining = pending; remaining > 0; --remaining) {
            for (auto& actor : group.actors) {
                if (actor.pending < remaining) continue;
                auto* target = runtime.findObject(actor.id);
                if (!target) return fail("Missing predicted actor");
                auto input = actor.queue[(state_->next - remaining) % history];
                if (auto s = custom(*target, actor, input, rate); !s) return s;
            }
        }
        bool correction{};
        for (auto& actor : group.actors) {
            actor.pending = std::min(actor.pending, pending);
            auto* target = runtime.findObject(actor.id);
            if (!target) return fail("Missing predicted actor");
            auto& position = target->transform().position;
            Vec3 p = position;
            // The default movement has no inter-actor effects. Resolve
            // each ECS handle only once for the entire replay window.
            if (!state_->simulate && actor.pending) {
                const float distance = actor.stride(rate);
                const unsigned held = std::min<unsigned>(actor.pending, actor.held);
                for (unsigned n = actor.pending; n > held; --n)
                    if (!translate(p, actor.queue[(state_->next - n) % history], distance))
                        return fail("Invalid predicted position");
                // A held direction still advances one checked step at a
                // time. Its scaled displacement is invariant across steps.
                const auto delta = offset(distance, actor.input);
                for (unsigned n = held; n; --n)
                    if (!translate(p, delta))
                        return fail("Invalid predicted position");
                position = p;
            }
            const auto previous = actor.previous;
            correction |= actor.predicted && (previous.x != p.x || previous.y != p.y || previous.z != p.z);
            actor.previous = p;
            actor.predicted = true;
        }
        if (correction) ++metrics.corrections;
        metrics.pending = pending;
        metrics.replayed += pending;
        state_->ack = ack;
        state_->owner = player;
        return {};
    }

    [[nodiscard]] Status predict(auto& runtime, unsigned player, unsigned rate, SceneCommands& out, Metrics& metrics) {
        out = {};
        if (validPlayer(player) && state_ && state_->groups[player - 1].actors.size() > 1)
            return fail("Use SceneInputs for multiple predicted actors");
        if (auto s = sample(runtime, player, rate, metrics); !s) return s;
        if (metrics.pending && !state_->groups[player - 1].actors.empty())
            emit(state_->groups[player - 1].actors.front(), std::min(metrics.pending, SceneCommands::capacity), out);
        return {};
    }

    [[nodiscard]] Status predict(auto& runtime, unsigned player, unsigned rate, SceneInputs& out, Metrics& metrics) {
        auto sampled = sample(runtime, player, rate, metrics);
        if (!sampled || !metrics.pending) {
            out.actors.clear();
            out.first = out.count = 0;
            return sampled;
        }
        const auto& actors = state_->groups[player - 1].actors;
        // Include at least one complete tick even with all 32 KiB of the
        // scene dedicated to actors. Reserve room for the transport header.
        unsigned count = SceneCommands::capacity;
        constexpr unsigned budget = NetworkSession::maxBytes - 64;
        if (actors.size() > budget / (5 + SceneCommands::capacity * 3))
            count = (budget / unsigned(actors.size()) - 5) / 3;
        out.first = state_->ack + 1;
        out.count = std::min(metrics.pending, count);
        if (out.actors.size() != actors.size()) out.actors.resize(actors.size());
        auto it = out.actors.begin();
        for (const auto& actor : actors) {
            if (metrics.pending - actor.pending >= out.count) continue;
            emit(actor, out.count, *it++);
        }
        out.actors.erase(it, out.actors.end());
        return {};
    }
};
}
#endif
