#pragma once

#include <Alpha/Engine/GameObject.hpp>
#include <Alpha/Engine/detail/GameArenas.hpp>
#include <Alpha/Engine/NavMesh.hpp>
#include <Alpha/Engine/NpcComponents.hpp>
#if !ALPHA_PS1 || ALPHA_SCENE_CHARACTER_MOTOR
#include <Alpha/Engine/CharacterMotor.hpp>
#endif
#if ALPHA_SCENE_MOTION_LINK || ALPHA_EDITOR
#include <Alpha/Engine/AnimationMotionLink.hpp>
#endif
#if ALPHA_SCENE_RAGDOLLS || ALPHA_EDITOR
#include <Alpha/Engine/PhysicsEffects.hpp>
#endif

namespace Alpha::Engine::AI {

// One instance per scene, owned by the simulation system. All storage is
// bounded. Long paths are followed in slices, sharing one A* workspace.
#if ALPHA_PS1
template<unsigned Actors = 12, unsigned Targets = 8, unsigned Triangles = 2048, unsigned Bodies = 32>
#else
template<unsigned Actors = 128, unsigned Targets = 64, unsigned Triangles = 4096, unsigned Bodies = 256>
#endif
class NpcSystem {
    static_assert(Actors && Targets && Triangles && Triangles <= ~0u / 2 && Bodies);
    using Mesh = Physics::NavMesh;
    using Id = decltype(std::declval<GameObject&>().id());
    static constexpr float epsilon = .0001f;
    struct Route {
        std::array<Vec3, 6> steps{};
        Vec3 goal{};
        unsigned next{}, count{};
        float retry{};
        void clear() { next = count = 0; retry = 0; }
    };
    struct Member {
        Id id{};
        unsigned source{};
        Route route;
    };
    struct Population {
        std::array<Member, Actors> members{};
        std::array<Id, Targets> targets{};
        std::array<Id, Bodies> bodies{};
        std::array<unsigned, Actors> active{};
        std::array<Agent, Actors> crowd{};
        std::array<Stimulus, Targets> stimuli{};
        std::array<float, Targets> targetFloor{};
        std::array<Physics::Collider3D, Bodies> solids{};
    };
    static_assert(std::is_trivially_destructible_v<Population> && sizeof(Population) <= ~0u);
    Population* population_{};
    unsigned memberCount_{}, targetCount_{}, bodyCount_{};
    const void* owner_{};
    std::uint64_t revision_{};
    bool capture_{};
    unsigned activeCount_{}, stimulusCount_{}, solidCount_{}, first_{}, plans_{};

    // Allocate only on first use or when a larger resident mesh arrives.
    // Storage is scratch: growth never copies an old path or triangle set.
    template<class T> struct Buffer {
        static_assert(std::is_trivially_destructible_v<T>);
        std::span<T> values;
        ~Buffer() { detail::sceneArena().release(values.data()); }
        bool ensure(unsigned n) {
            if (n <= values.size()) return true;
            if (n > ~0u / sizeof(T)) return false;
            detail::sceneArena().release(values.data());
            values = {};
            auto* memory = detail::sceneArena().allocate(unsigned(n * sizeof(T)));
            if (!memory) return false;
            values = {::new (memory) T[n], n};
            return true;
        }
    };
    Buffer<Physics::NavTriangle> triangles_;
    Buffer<Physics::NavVisit> visits_;
    Buffer<Vec3> path_;
    const void* map_{};
    unsigned loaded_{}, evicted_{}, level_{}, triangleCount_{};

    void clearRoutes() {
        for (unsigned i = 0; i < memberCount_; ++i) population_->members[i].route.clear();
    }

    template<bool Capture> Status collect(auto& runtime, float dt) {
        activeCount_ = stimulusCount_ = solidCount_ = plans_ = 0;
        if (!(dt >= 0 && std::isfinite(dt))) return fail("Invalid NPC time step");
        if (!dt || !runtime.template mayHaveComponent<Npc>()) return {};
        auto revision = runtime.membershipRevision();
        if (!revision) return fail(revision.error());
        if (owner_ != &runtime || revision_ != *revision || capture_ != Capture) {
            if (!population_) {
                // Desktop editors can include the system for every scene.
                // Cache a negative result until component membership changes.
                bool any{};
                runtime.template each<Npc>([&](Npc&) { any = true; });
                if (!any) {
                    owner_ = &runtime;
                    revision_ = *revision;
                    capture_ = Capture;
                    return {};
                }
                auto* memory = detail::sceneArena().allocate(sizeof(Population));
                if (!memory) return fail("Cannot reserve NPC population");
                population_ = ::new (memory) Population{};
            }
            owner_ = nullptr;
            memberCount_ = targetCount_ = bodyCount_ = 0;
            bool overflow{};
            runtime.template each<GameObject>([&](auto& object) {
                auto* npc = object.template getComponent<Npc>();
                auto* target = object.template getComponent<NpcTarget>();
                if (npc) {
                    if (memberCount_ < Actors) population_->members[memberCount_++] = {object.id(), 0, {}};
                    else overflow = true;
                }
                if (target) {
                    if (targetCount_ < Targets) population_->targets[targetCount_++] = object.id();
                    else overflow = true;
                }
                if constexpr (Capture) {
                    if (!npc && !target && object.template getComponent<Physics::RigidBody3D>()) {
                        if (bodyCount_ < Bodies) population_->bodies[bodyCount_++] = object.id();
                        else overflow = true;
                    }
                }
            });
            if (memberCount_ && overflow) return fail("NPC, target or obstacle capacity exceeded");
            owner_ = &runtime;
            revision_ = *revision;
            capture_ = Capture;
        }
        for (unsigned i = 0; i < memberCount_; ++i) {
            auto* object = runtime.findObject(population_->members[i].id);
            if (!object || !object->active()) {
                population_->members[i].route.clear();
                continue;
            }
            auto* npc = object->template getComponent<Npc>();
            auto* patrol = object->template getComponent<Patrol>();
            auto p = object->transform().position;
            if (!npc || !npc->valid() || (patrol && !patrol->valid()) || !Physics::query::finite(p))
                return fail("Invalid NPC or patrol");
            Agent agent{object->id(), p, npc->velocity, npc->radius, npc->height};
#if !ALPHA_PS1 || ALPHA_SCENE_CHARACTER_MOTOR
            if (auto* motor = object->template getComponent<Physics::CharacterMotor>()) {
                const auto capsule = npc->capsule(*object);
                if (!motor->valid() || !capsule.valid()) return fail("Invalid NPC motor or capsule");
                agent.radius = capsule.radius;
                agent.height = capsule.height;
                agent.velocity = motor->velocity;
            }
#endif
            agent.position.y += agent.height * .5f;
            population_->active[activeCount_] = i;
            population_->crowd[activeCount_++] = agent;
        }
        if (!activeCount_) return {};
        for (unsigned i = 0; i < targetCount_; ++i) {
            auto* object = runtime.findObject(population_->targets[i]);
            if (!object || !object->active()) continue;
            auto* target = object->template getComponent<NpcTarget>();
            auto p = object->transform().position;
            if (!target || !target->valid() || !Physics::query::finite(p)) return fail("Invalid NPC target");
            population_->targetFloor[stimulusCount_] = p.y;
            p.y += target->eyeHeight;
            population_->stimuli[stimulusCount_++] = {object->id(), p, target->noise, target->layer};
        }
        if constexpr (Capture) {
            for (unsigned i = 0; i < bodyCount_; ++i) {
                auto* object = runtime.findObject(population_->bodies[i]);
                if (!object) continue;
#if ALPHA_SCENE_RAGDOLLS || ALPHA_EDITOR
                if (object->template getComponent<Physics::RagdollBone3D>() &&
                    object->template getComponent<Physics::RigidBody3D>()->fixed) continue;
#endif
                if (population_->solids[solidCount_].capture(*object)) ++solidCount_;
            }
        }
        return {};
    }

    Status travel(auto& runtime, auto& scenes) {
        auto& world = scenes.world;
        for (unsigned i = 0; i < activeCount_; ++i) {
            auto& member = population_->members[population_->active[i]];
            auto* object = runtime.findObject(member.id);
            const auto& npc = *object->template getComponent<Npc>();
            if (!npc.travel) continue;
            if (!npc.travellerKey && !member.source) {
                const auto& level = scenes.currentLevel();
                for (unsigned slot = 0; slot < level.count; ++slot)
                    if (scenes.object(runtime, slot) == object) {
                        member.source = level.sourceIds[slot];
                        break;
                    }
                if (!member.source) return fail("A spawned NPC needs a stable traveller key");
            }
            auto key = npc.travellerKey ? npc.travellerKey : member.source;
            if (world.tracked(key)) {
                if (world.find(key) != object) return fail("NPC traveller key already in use");
            } else if (auto s = npc.travellerKey ? world.track(key, *object) : world.follow(key); !s) return s;
        }
        return {};
    }

    // Ignore grazing contacts such as the walkable floor underneath a capsule.
    template<class Queries> struct Blocking {
        const Queries& queries;
        float lift{};
        auto capsuleCast(Vec3 start, Vec3 delta, float radius, float height, Physics::QueryFilter filter) const {
            start.y += lift;
            return queries.capsuleCast(start, delta, radius, height - 2 * lift, filter, true);
        }
    };

    static float planar(Vec3 p) { return std::sqrt(p.x * p.x + p.z * p.z); }

    Status move(auto& object, const Agent& self, Route& route, const Mesh* mesh, float dt, const auto& queries) {
        using namespace Physics::query;
        using Mode = Npc::Mode;
        auto& pose = object.transform();
        auto& npc = *object.template getComponent<Npc>();
        auto* patrol = object.template getComponent<Patrol>();
        float lift{};
#if !ALPHA_PS1 || ALPHA_SCENE_CHARACTER_MOTOR
        auto* motor = object.template getComponent<Physics::CharacterMotor>();
        if (motor) {
            motor->desiredVelocity = {};
            // Leave low risers to the motor. A full-height lookahead would
            // reject the route before the capsule can attempt the step.
            lift = .5f * std::min(npc.capsule(object).stepHeight, self.height - 2 * self.radius);
        } else npc.velocity = {};
#else
        npc.velocity = {};
#endif
#if ALPHA_SCENE_MOTION_LINK || ALPHA_SCENE_RAGDOLLS || ALPHA_EDITOR
        bool fallen{};
#if ALPHA_SCENE_MOTION_LINK || ALPHA_EDITOR
        if (auto* link = object.template getComponent<Animation::MotionLink>())
            fallen = link->ragdoll || link->blend > 0;
#endif
#if ALPHA_SCENE_RAGDOLLS || ALPHA_EDITOR
        if (auto* ragdoll = object.template getComponent<Physics::Ragdoll3D>()) fallen |= ragdoll->released;
#endif
        if (fallen) {
            npc.mode = Mode::Idle;
            npc.velocity = {};
            route.clear();
            return {};
        }
#endif
        Vec3 forward = Levels::Basis({0, pose.rotation.y, 0}).world({0, 0, -1});
        npc.focus = npc.perception.update(queries, self.id, self.position, forward,
                                          {population_->stimuli.data(), stimulusCount_}, npc.focus, dt);
        Vec3 goal;
        float speed, stop;
        if (npc.focus) {
            npc.mode = npc.focus.sense == Observation::Sight ? Mode::Pursuit : Mode::Investigate;
            // Visibility uses the eye position. Navigate to the observed floor
            // so a low ceiling cannot attract a pursuer onto the floor above.
            if (npc.focus.sense != Observation::Memory)
                for (unsigned i = 0; i < stimulusCount_; ++i)
                    if (population_->stimuli[i].id == npc.focus.id) {
                        npc.focus.position.y = population_->targetFloor[i];
                        break;
                    }
            goal = npc.focus.position;
            speed = npc.chaseSpeed;
            stop = npc.stopDistance;
        } else if (patrol && patrol->count) {
            if (patrol->next >= patrol->count) patrol->next = 0;
            if (patrol->waiting > 0) {
                patrol->waiting = std::max(0.f, patrol->waiting - dt);
                npc.mode = Mode::Waiting;
                route.clear();
                return {};
            }
            npc.mode = Mode::Patrol;
            goal = patrol->points[patrol->next];
            speed = npc.speed;
            stop = 0;
        } else {
            npc.mode = Mode::Idle;
            route.clear();
            return {};
        }
        auto blocked = [&]() -> Status {
            npc.mode = Mode::Blocked;
            route.clear();
            route.goal = goal;
            route.retry = .25f;
            return {};
        };
        Vec3 start = pose.position;
        if (mesh) {
            if (!mesh->ground(start, .5f, start.y) ||
                !mesh->ground(goal, npc.focus ? std::max(2.f, npc.height) : .5f, goal.y)) return blocked();
        } else goal.y = start.y;
        auto delta = sub(goal, start);
        auto face = [&](Vec3 d) {
            if (planar(d) > epsilon) pose.rotation.y = std::atan2(-d.x, -d.z) / Levels::Basis::rad;
        };
        if (length(delta) <= stop + epsilon) {
            if (npc.focus) face(delta);
            else {
                patrol->advance();
                if (patrol->waiting > 0) npc.mode = Mode::Waiting;
            }
            route.clear();
            return {};
        }
        if (!speed) {
            route.clear();
            return {};
        }
        Blocking blockers{queries, lift};
        Physics::NavObstaclePolicy<decltype(blockers)> policy{blockers, self.radius, self.height,
                                                              {npc.obstacles, self.id}};
        Vec3 waypoint = goal;
        if (mesh) {
            if (length(sub(route.goal, goal)) > .2f) route.clear();
            if (route.retry > 0) {
                route.retry -= dt;
                npc.mode = Mode::Blocked;
                return {};
            }
            while (route.next < route.count && planar(sub(route.steps[route.next], start)) <= epsilon)
                ++route.next;
            if (route.next == route.count) {
                if (plans_ >= plansPerStep) {
                    npc.mode = Mode::Planning;
                    return {};
                }
                ++plans_;
                auto path = mesh->findPath(start, goal, visits_.values, path_.values, policy);
                if (!path) {
                    if (path.status == Physics::NavPath::Status::NeedScratch ||
                        path.status == Physics::NavPath::Status::NeedWaypoints)
                        return fail("NPC navigation capacity exceeded");
                    return blocked();
                }
                route.clear();
                route.goal = goal;
                for (unsigned i = 1; i < path.size && route.count < route.steps.size(); ++i) {
                    if (planar(sub(path_.values[i], start)) <= epsilon) continue;
                    route.steps[route.count++] = path_.values[i];
                }
                if (!route.count) return blocked();
            }
            waypoint = route.steps[route.next];
        } else {
            route.steps[0] = goal;
            route.next = 0;
            route.count = 1;
        }
        auto heading = sub(waypoint, start);
        heading.y = 0;
        const float distance = planar(heading);
        if (distance <= epsilon) return blocked();
        auto desired = mul(heading, speed / distance);
        Avoidance avoidance{std::max(npc.horizon, dt), 0, npc.obstacles};
        Agent probe = self;
        probe.position.y += lift;
        probe.height -= 2 * lift;
        auto steering = avoidance.steer(queries, probe, desired, {population_->crowd.data(), activeCount_});
        const float limit = std::max(0.f, std::min(distance, length(delta) - stop));
        const float time = std::min({dt, steering.safeTime, limit / speed});
        auto motion = mul(steering.velocity, time);
        if (mesh) motion = mesh->steer(start, motion, policy);
        if (!finite(motion) || !length(motion)) return blocked();
        face(motion);
#if !ALPHA_PS1 || ALPHA_SCENE_CHARACTER_MOTOR
        if (motor) {
            motor->desiredVelocity = {motion.x / dt, 0, motion.z / dt};
            return {};
        }
#endif
        pose.position = add(start, motion);
        npc.velocity = {motion.x / dt, motion.y / dt, motion.z / dt};
        return {};
    }

    Status simulate(auto& runtime, const Mesh* mesh, float dt, const auto& queries) {
        if (mesh) {
            if (mesh->triangleCount() > Triangles) return fail("NPC navigation capacity exceeded");
            const auto count = unsigned(mesh->triangleCount());
            if (!visits_.ensure(count) || !path_.ensure(count * 2)) return fail("Cannot reserve NPC path workspace");
        }
        // Snapshot perception and neighbour motion before moving anyone.
        // Rotate the first planner to avoid starving later NPCs under load.
        first_ %= activeCount_;
        for (unsigned n = 0; n < activeCount_; ++n) {
            const unsigned i = (first_ + n) % activeCount_;
            auto& member = population_->members[population_->active[i]];
            auto* object = runtime.findObject(member.id);
            if (auto s = move(*object, population_->crowd[i], member.route, mesh, dt, queries); !s) return s;
        }
        first_ = (first_ + 1) % activeCount_;
        return {};
    }

    Status run(auto& runtime, auto& scenes, float dt, const auto& queries) {
        if constexpr (requires { scenes.world.navigation(); }) {
            auto& world = scenes.world;
            const auto usage = world.usage();
            if (usage.budget) {
                if (map_ != &world || level_ != scenes.revision() || loaded_ != usage.loaded || evicted_ != usage.evicted) {
                    map_ = nullptr;
                    auto count = world.navigation();
                    if (!count) return fail(count.error());
                    if (*count > Triangles) return fail("NPC navigation capacity exceeded");
                    if (!triangles_.ensure(*count)) return fail("Cannot reserve resident NPC navigation");
                    if (*count)
                        if (auto result = world.navigation(triangles_.values); !result) return fail(result.error());
                    triangleCount_ = *count;
                    loaded_ = usage.loaded;
                    evicted_ = usage.evicted;
                    level_ = scenes.revision();
                    map_ = &world;
                    clearRoutes();
                }
                if (auto s = travel(runtime, scenes); !s) return s;
                const Mesh mesh(triangles_.values.first(triangleCount_));
                return simulate(runtime, &mesh, dt, queries);
            }
        }
        map_ = nullptr;
        if constexpr (requires { Mesh(scenes.navigation()); }) {
            const Mesh mesh(scenes.navigation());
            return simulate(runtime, &mesh, dt, queries);
        } else return simulate(runtime, nullptr, dt, queries);
    }

  public:
    NpcSystem() = default;
    NpcSystem(const NpcSystem&) = delete;
    NpcSystem& operator=(const NpcSystem&) = delete;
    ~NpcSystem() { detail::sceneArena().release(population_); }

    unsigned plansPerStep{Actors <= 16 ? 2u : 8u};
    unsigned plans() const { return plans_; }
    unsigned active() const { return activeCount_; }
    void invalidate() { map_ = owner_ = nullptr; activeCount_ = 0; }

    // The path is the remaining portion of the bounded route, valid only
    // during the callback. Direct steering has a single destination.
    void visitRoutes(auto&& visit) const {
        for (unsigned i = 0; i < activeCount_; ++i) {
            const auto& member = population_->members[population_->active[i]];
            const auto& route = member.route;
            if (route.next < route.count)
                visit(member.id, std::span<const Vec3>(route.steps.data() + route.next, route.count - route.next));
        }
    }

    template<bool Indexed = false>
    [[nodiscard]] Status step(auto& runtime, const Mesh& mesh, float dt,
                              const Physics::PhysicsQueries<3, Indexed>& queries = Physics::Queries3D({})) {
        if (auto s = collect<false>(runtime, dt); !s || !activeCount_) return s;
        if (map_ != &mesh) {
            map_ = &mesh;
            clearRoutes();
        }
        return simulate(runtime, &mesh, dt, queries);
    }

    template<bool Indexed>
    [[nodiscard]] Status update(auto& runtime, auto& scenes, float dt,
                                const Physics::PhysicsQueries<3, Indexed>& queries) {
        if (auto s = collect<false>(runtime, dt); !s || !activeCount_) return s;
        return run(runtime, scenes, dt, queries);
    }

    [[nodiscard]] Status update(auto& runtime, auto& scenes, float dt) {
        if constexpr (requires { update(runtime, scenes, dt, scenes.physics.queries3D()); }) {
            if (auto s = collect<false>(runtime, dt); !s || !activeCount_) return s;
            return run(runtime, scenes, dt, scenes.physics.queries3D());
        } else {
            constexpr bool capture = requires { scenes.physics.solid; };
            if (auto s = collect<capture>(runtime, dt); !s || !activeCount_) return s;
            return run(runtime, scenes, dt, Physics::Queries3D({population_->solids.data(), solidCount_}));
        }
    }
};

} // namespace Alpha::Engine::AI
