#pragma once
#include <Alpha/Engine/SimulationFeatures.hpp>

#include <Alpha/Engine/FixedMath.hpp>
#include <Alpha/Engine/FrameClock.hpp>
#include <Alpha/Engine/FrameProfiler.hpp>
#include <Alpha/Engine/GameObject.hpp>
#include <Alpha/Engine/detail/GameArenas.hpp>
#include <Alpha/Engine/NavMesh.hpp>
#include <Alpha/Engine/NpcComponents.hpp>
#include <Alpha/Engine/NpcCrowd.hpp>
#if ALPHA_HAS_ADAPTIVE_UPDATE
#include <Alpha/Engine/AdaptiveUpdate.hpp>
#endif
#if ALPHA_HAS_DYNAMIC_NAVIGATION
#include <Alpha/Engine/NpcNavigation.hpp>
#endif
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

struct PatrolDecision {
    using Mode = Npc::Mode;
    struct Destination {
        Vec3 goal;
        float speed, stop;
    };
    static bool chooseDestination(Npc& npc, Patrol* patrol, float dt, Destination& target) {
        if (npc.focus) {
            npc.mode = npc.focus.sense == Observation::Sight ? Mode::Pursuit : Mode::Investigate;
            target = {npc.focus.position, npc.chaseSpeed, npc.stopDistance};
        } else if (patrol && patrol->count) {
            if (patrol->next >= patrol->count) patrol->next = 0;
            if (patrol->waiting > 0) {
                patrol->waiting = std::max(0.f, patrol->waiting - dt);
                npc.mode = Mode::Waiting;
                return false;
            }
            npc.mode = Mode::Patrol;
            target = {patrol->points[patrol->next], npc.speed, 0};
        } else {
            npc.mode = Mode::Idle;
            return false;
        }
        return true;
    }
};

// One instance per scene, owned by the simulation system. All storage is
// bounded. Long paths are followed in slices, sharing one A* workspace.
#if ALPHA_PS1
template<unsigned Actors = 12, unsigned Targets = 8, unsigned Triangles = 2048, unsigned Bodies = 32, class Decision = PatrolDecision>
#else
template<unsigned Actors = 128, unsigned Targets = 64, unsigned Triangles = 4096, unsigned Bodies = 256, class Decision = PatrolDecision>
#endif
class NpcSystem {
    static_assert(Actors && Targets && Triangles && Triangles <= ~0u / 2 && Bodies);
    using Mesh = Physics::NavMesh;
    static constexpr bool dynamic = ALPHA_HAS_DYNAMIC_NAVIGATION;
    using Id = decltype(std::declval<GameObject&>().id());
    static constexpr float epsilon = .0001f;
    static constexpr unsigned segment = 6;
    struct Route {
        std::array<Vec3, segment> steps{};
        Vec3 goal{};
        unsigned next{}, count{};
        float retry{};
        float facingX{}, facingZ{}, yaw{};
#if ALPHA_HAS_DYNAMIC_NAVIGATION
        unsigned link{Physics::NavTriangle::none};
        bool reverse{};
#endif
        void clear() {
            next = count = 0;
            retry = 0;
#if ALPHA_HAS_DYNAMIC_NAVIGATION
            link = Physics::NavTriangle::none;
#endif
        }
    };
    struct Member {
        Id id{};
        unsigned source{};
        Route route;
    };
    // Copy portal positions, never live triangle or component references.
    // A route with a special traversal stays private to its original rider.
    struct SharedRoute {
        std::array<Vec3, segment> steps{};
        Vec3 goal{};
        unsigned from{}, count{};
    };
    struct Population {
        std::array<Member, Actors> members{};
        std::array<Id, Targets> targets{};
        std::array<Id, Bodies> bodies{};
        std::array<unsigned, Actors> active{};
        NpcCrowd<Actors, Targets> crowd;
        std::array<float, Targets> targetFloor{};
        std::array<Physics::Collider3D, Bodies> solids{};
        const Physics::NavTriangle* geometry{};
        unsigned cells{};
        unsigned cached{}, replacement{};
    };
    static_assert(std::is_trivially_destructible_v<Population> && sizeof(Population) <= ~0u);
    Population* population_{};
    unsigned memberCount_{}, targetCount_{}, bodyCount_{};
    const void* owner_{};
    std::uint64_t revision_{};
    bool capture_{};
    unsigned activeCount_{}, stimulusCount_{}, solidCount_{}, first_{}, plans_{}, reused_{}, reduced_{}, queued_{};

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
    Buffer<SharedRoute> shared_;

    void clearCache() {
        population_->cached = population_->replacement = 0;
    }
    bool reuse(const Mesh& mesh, Vec3 start, Vec3 goal, const auto& clear, Route& route) {
        const auto& p = *population_;
        unsigned cell = Physics::NavTriangle::none;
        for (const auto& entry : shared_.values.first(p.cached)) {
            if (entry.goal.x != goal.x || entry.goal.z != goal.z || entry.goal.y != goal.y) continue;
            if (cell == Physics::NavTriangle::none) cell = mesh.locate<dynamic>(start);
            if (cell != entry.from) continue;
            // The first leg is different for each actor. Test the remaining
            // legs too: physical obstacles and the actor's capsule can change
            // independently of the navigation mesh.
            Vec3 previous = start;
            unsigned count{};
            for (unsigned i = 0; i < entry.count; ++i) {
                const auto point = entry.steps[i];
                if (planar(Physics::query::sub(point, start)) <= epsilon) continue;
                if (!clear(previous, point)) {
                    count = 0;
                    break;
                }
                route.steps[count++] = previous = point;
            }
            if (!count) continue;
            route.clear();
            route.goal = goal;
            route.count = count;
            ++reused_;
            return true;
        }
        return false;
    }
    void remember(const Mesh& mesh, Vec3 start, Vec3 goal, const Physics::NavPath& path) {
        if (path.link != Physics::NavTriangle::none || path.size <= 1) return;
        auto& p = *population_;
        auto& entry = shared_.values[p.replacement];
        entry.goal = goal;
        entry.from = mesh.locate<dynamic>(start);
        entry.count = std::min(segment, path.size - 1);
        for (unsigned i = 0; i < entry.count; ++i) entry.steps[i] = path_.values[i + 1];
        if (p.cached < shared_.values.size()) ++p.cached;
        if (++p.replacement == shared_.values.size()) p.replacement = 0;
    }
#if ALPHA_HAS_DYNAMIC_NAVIGATION
    using Navigation = NpcNavigation<Buffer, Bodies>;
    Navigation* navigation_{};
    bool reserveNavigation() {
        if (navigation_) return true;
        auto* memory = detail::sceneArena().allocate(sizeof(Navigation));
        if (!memory) return false;
        navigation_ = ::new (memory) Navigation{};
        return true;
    }
    void invalidateRoutes(const SpatialBounds* dirty, unsigned link) {
        if (!dirty && link == Physics::NavTriangle::none) return clearRoutes();
        clearCache();
        for (unsigned i = 0; i < activeCount_; ++i) {
            auto& route = population_->members[population_->active[i]].route;
            if (route.retry > 0 || (!dirty && route.link == link)) {
                route.clear();
                continue;
            }
            if (!dirty || route.next == route.count) continue;
            auto foot = population_->crowd.agents[i].position;
            foot.y -= population_->crowd.agents[i].height * .5f;
            auto area = SpatialBounds::around(foot, {0, .01f, 0});
            area.include({route.goal, route.goal});
            for (unsigned j = route.next; j < route.count; ++j)
                area.include({route.steps[j], route.steps[j]});
            if (dirty->intersects(area)) route.clear();
        }
    }
#endif
    const void* map_{};
    unsigned loaded_{}, evicted_{}, level_{}, triangleCount_{};

    void clearRoutes() {
        clearCache();
        for (unsigned i = 0; i < memberCount_; ++i) population_->members[i].route.clear();
    }

    template<bool Capture> Status collect(auto& runtime, float dt) {
        activeCount_ = stimulusCount_ = solidCount_ = plans_ = reused_ = reduced_ = queued_ = 0;
#if ALPHA_HAS_DYNAMIC_NAVIGATION
        if (navigation_) navigation_->touched = navigation_->generated = 0;
#endif
        if (!(dt >= 0 && std::isfinite(dt))) return fail("Invalid NPC time step");
        if (!dt || !runtime.template mayHaveComponent<Npc>()) return {};
#if !ALPHA_PS1
        auto zone = FrameProfiler::zone(runtime, "AI", "Npc, Patrol and NpcTarget");
#endif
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
            clearCache();
            memberCount_ = targetCount_ = bodyCount_ = 0;
            bool overflow{};
#if ALPHA_HAS_DYNAMIC_NAVIGATION
            unsigned obstacles{}, links{};
#endif
            runtime.template each<GameObject>([&](auto& object) {
#if ALPHA_HAS_DYNAMIC_NAVIGATION
                obstacles += object.template getComponent<Physics::NavObstacle>() != nullptr;
                links += object.template getComponent<Physics::NavLink>() != nullptr;
#endif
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
#if ALPHA_HAS_DYNAMIC_NAVIGATION
            if (memberCount_ && (navigation_ || obstacles || links)) {
                if (!reserveNavigation()) return fail("Cannot reserve NPC navigation");
                if (auto s = navigation_->collect(runtime, obstacles, links); !s) return s;
            }
#endif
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
            population_->crowd.agents[activeCount_++] = agent;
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
            population_->crowd.stimuli[stimulusCount_++] = {object->id(), p, target->noise, target->layer};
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

    static float planar(Vec3 p) {
        if (!p.x) return std::abs(p.z);
        if (!p.z) return std::abs(p.x);
        return std::sqrt(p.x * p.x + p.z * p.z);
    }

#if ALPHA_HAS_DYNAMIC_NAVIGATION
    static Status traverse(Npc& npc, Transform& pose, float dt, const auto& policy) {
        using namespace Physics::query;
        auto& link = npc.crossing;
        npc.traversing = true;
        npc.velocity = {};
        const float elapsed = std::min(npc.elapsed + dt, link.wait + link.duration);
        const auto fraction = [&](float t) {
            return t >= link.wait + link.duration ? 1.f : std::max(0.f, (t - link.wait) / link.duration);
        };
        const float t = fraction(elapsed);
        if (t > 0 && !policy(link, fraction(npc.elapsed), t)) {
            npc.mode = Npc::Mode::Blocked;
            return {};
        }
        npc.elapsed = elapsed;
        npc.mode = t > 0 ? Npc::Mode::Traversing : Npc::Mode::Waiting;
        auto next = link.position(t);
        npc.velocity = mul(sub(next, pose.position), 1 / dt);
        pose.position = next;
        const auto heading = sub(link.to, link.from);
        if (planar(heading) > epsilon) pose.rotation.y = std::atan2(-heading.x, -heading.z) / Levels::Basis::rad;
        if (t >= 1) link.enabled = false;
        return {};
    }
#endif

    bool clearPath(const Agent& probe, Vec3 desired, float horizon, unsigned mask) const {
        if (!capture_) return false;
        const auto p = probe.position;
        const auto half = probe.height * .5f + epsilon;
        for (unsigned i = 0; i < solidCount_; ++i) {
            const auto& box = population_->solids[i];
            if (!(box.layer & mask) || box.id == probe.id) continue;
            if (box.rotation.x || box.rotation.y || box.rotation.z) return false;
            if (std::abs(p.y - box.center.y) > box.half.y + box.radius + half) continue;
            const auto x = desired.x * horizon, z = desired.z * horizon;
            const auto radius = probe.radius + epsilon;
            if (std::abs(p.x + .5f * x - box.center.x) > box.half.x + box.radius + radius + .5f * std::abs(x) ||
                std::abs(p.z + .5f * z - box.center.z) > box.half.z + box.radius + radius + .5f * std::abs(z)) continue;
            return false;
        }
        return true;
    }

    using Mode = Npc::Mode;
    struct Stride {
        Vec3 start;
        float dt, speed, limit;
    };

#if ALPHA_SCENE_MOTION_LINK || ALPHA_SCENE_RAGDOLLS || ALPHA_EDITOR
    static bool hasFallen(auto& object) {
        bool fallen{};
#if ALPHA_SCENE_MOTION_LINK || ALPHA_EDITOR
        if (auto* link = object.template getComponent<Animation::MotionLink>())
            fallen = link->ragdoll || link->blend > 0;
#endif
#if ALPHA_SCENE_RAGDOLLS || ALPHA_EDITOR
        if (auto* ragdoll = object.template getComponent<Physics::Ragdoll3D>()) fallen |= ragdoll->released;
#endif
        return fallen;
    }
#endif
#if ALPHA_HAS_DYNAMIC_NAVIGATION
    static bool canTraverse(const Npc& npc, const Mesh* mesh) {
        // Before departure a disabled connection cancels boarding. After
        // departure a streamed-out source cannot strand a rider in space.
        if (npc.elapsed > npc.crossing.wait) return true;
        if (mesh)
            for (const auto& c : mesh->links())
                if (!c.obstructed && (c.link == npc.crossing ||
                    (c.link.bidirectional && c.link.oriented(true) == npc.crossing))) return true;
        return false;
    }
#endif

    void observe(Npc& npc, const Agent& self, float yaw, float dt, const auto& queries, bool deferred) {
        // Even on deferred ticks observe a one-tick sound or an arriving
        // target immediately, and age existing memories at simulation rate.
        if (!npc.focus && !stimulusCount_) return;
        const auto sources = stimulusCount_ ? population_->crowd.sources(self, npc.perception, deferred)
                                            : NpcSelection<Stimulus>{};
        if (!npc.focus && sources.empty()) return;
        Vec3 forward{0, 0, -1};
        if (!sources.empty() && npc.perception.sight) {
            const float angle = yaw * Levels::Basis::rad;
#if ALPHA_PS1
            const auto [s, c] = FixedMath::rotation(angle);
            forward = {-s, 0, -c};
#else
            forward = {-std::sin(angle), 0, -std::cos(angle)};
#endif
        }
        npc.focus = npc.perception.updateLocal(queries, self.id, self.position, forward, sources, npc.focus, dt);
        // Visibility uses the eye position. Navigate to the observed floor
        // so a low ceiling cannot attract a pursuer onto the floor above.
        if (npc.focus && npc.focus.sense != Observation::Memory)
            for (unsigned i = 0; i < stimulusCount_; ++i)
                if (population_->crowd.stimuli[i].id == npc.focus.id) {
                    npc.focus.position.y = population_->targetFloor[i];
                    break;
                }
    }

    static void face(Transform& pose, Route& route, Vec3 d) {
        if (d.x != route.facingX || d.z != route.facingZ) {
            if (std::abs(d.x) <= epsilon && std::abs(d.z) <= epsilon && planar(d) <= epsilon) return;
            route.facingX = d.x;
            route.facingZ = d.z;
#if ALPHA_PS1
            route.yaw = FixedMath::heading(-d.x, -d.z) / Levels::Basis::rad;
#else
            route.yaw = std::atan2(-d.x, -d.z) / Levels::Basis::rad;
#endif
        }
        if (d.x || d.z) pose.rotation.y = route.yaw;
    }

    enum class Leg {
        Ready, Retry, Queued, Blocked, Capacity,
#if ALPHA_HAS_DYNAMIC_NAVIGATION
        Crossing,
#endif
    };
    template<class Policy>
    Leg plan(const Mesh& mesh, Route& route, Vec3 start, Vec3 goal, float dt, bool overBudget, const Policy& policy) {
        using namespace Physics::query;
        if (length(sub(route.goal, goal)) > .2f) route.clear();
        if (route.retry > 0) {
            route.retry -= dt;
            return Leg::Retry;
        }
        while (route.next < route.count && planar(sub(route.steps[route.next], start)) <= epsilon)
            ++route.next;
        if (route.next == route.count) {
#if ALPHA_HAS_DYNAMIC_NAVIGATION
            if (route.link < mesh.links().size()) return Leg::Crossing;
#endif
            reuse(mesh, start, goal, policy, route);
        }
        if (route.next == route.count) {
            if (plans_ >= plansPerStep || overBudget) {
                ++queued_;
                return Leg::Queued;
            }
            ++plans_;
            auto path = mesh.findPath<Policy, dynamic>(start, goal, visits_.values, path_.values, policy);
            if (!path) {
                if (path.status == Physics::NavPath::Status::NeedScratch ||
                    path.status == Physics::NavPath::Status::NeedWaypoints)
                    return Leg::Capacity;
                return Leg::Blocked;
            }
            remember(mesh, start, goal, path);
            route.clear();
            route.goal = goal;
            for (unsigned i = 1; i < path.size && route.count < route.steps.size(); ++i) {
#if ALPHA_HAS_DYNAMIC_NAVIGATION
                if (i == path.entry) {
                    route.link = path.link;
                    route.reverse = path.reverse;
                    if (planar(sub(path_.values[i], start)) > epsilon) route.steps[route.count++] = path_.values[i];
                    if (!route.count) return Leg::Crossing;
                    break;
                }
#endif
                if (planar(sub(path_.values[i], start)) <= epsilon) continue;
                route.steps[route.count++] = path_.values[i];
            }
            if (!route.count) return Leg::Blocked;
        }
        return Leg::Ready;
    }

    Steering avoid(const Agent& self, Vec3 desired, float speed, const Avoidance& avoidance, bool simple,
                   NeighbourRange& range, const auto& queries, const auto& stepLift) {
        const auto neighbours = population_->crowd.neighbours(self, speed, avoidance.horizon, range);
        // A full capsule contains the raised probe. An isolated agent
        // over a clear floor needs neither a capsule copy nor a lift.
        if (neighbours.empty() && clearPath(self, desired, avoidance.horizon, avoidance.obstacles))
            return Steering{desired, avoidance.horizon};
        const auto lift = stepLift();
        Agent probe = self;
        probe.position.y += lift;
        probe.height -= 2 * lift;
        if (lift && neighbours.empty() && clearPath(probe, desired, avoidance.horizon, avoidance.obstacles))
            return Steering{desired, avoidance.horizon};
        return avoidance.steerLocal(queries, probe, desired, neighbours, !simple);
    }

    template<bool Navigable, class World>
    static bool advance(Transform& pose, Route& route, Vec3& velocity, [[maybe_unused]] Vec3* motorVelocity,
                        const Stride& stride, const Steering& steering, const Mesh* mesh,
                        const Physics::NavObstaclePolicy<World>& policy) {
        using namespace Physics::query;
        const auto& [start, dt, speed, limit] = stride;
        // A full step can pass its velocity straight through to the motor.
        // Only divide to truncate the last stride or to recover a velocity
        // from a displacement corrected by the mesh.
        float time = std::min(dt, steering.safeTime);
        if (speed * time > limit) time = limit / speed;
        auto motion = mul(steering.velocity, time);
        if constexpr (Navigable) motion = mesh->steer<World, dynamic>(start, motion, policy);
        if (!finite(motion) || (!motion.x && !motion.y && !motion.z)) return false;
        face(pose, route, motion);
#if !ALPHA_PS1 || ALPHA_SCENE_CHARACTER_MOTOR
        if (motorVelocity) {
            *motorVelocity = !mesh && time == dt ? steering.velocity : Vec3{motion.x / dt, 0, motion.z / dt};
            return true;
        }
#endif
        pose.position = add(start, motion);
        velocity = !mesh && time == dt ? steering.velocity : Vec3{motion.x / dt, motion.y / dt, motion.z / dt};
        return true;
    }

    template<bool Navigable>
    Status move(auto& object, const Agent& self, Route& route, const Mesh* source, float dt,
                const auto& queries, bool overBudget, NeighbourRange& range) {
        using namespace Physics::query;
        const auto* mesh = Navigable ? source : nullptr;
        auto& pose = object.transform();
        auto& npc = *object.template getComponent<Npc>();
#if ALPHA_HAS_DYNAMIC_NAVIGATION
        npc.traversing = false;
#endif
        auto* patrol = object.template getComponent<Patrol>();
#if !ALPHA_PS1 || ALPHA_SCENE_CHARACTER_MOTOR
        auto* motor = object.template getComponent<Physics::CharacterMotor>();
        Vec3* motorVelocity = motor ? &motor->desiredVelocity : nullptr;
        if (motorVelocity) *motorVelocity = {};
        else npc.velocity = {};
#else
        constexpr Vec3* motorVelocity = nullptr;
        npc.velocity = {};
#endif
        // Leave low risers to the motor. A full-height lookahead would
        // reject the route before the capsule can attempt the step.
        auto stepLift = [&] {
#if !ALPHA_PS1 || ALPHA_SCENE_CHARACTER_MOTOR
            if (motor) return .5f * std::min(npc.capsule(object).stepHeight, self.height - 2 * self.radius);
#endif
            return 0.f;
        };
#if ALPHA_SCENE_MOTION_LINK || ALPHA_SCENE_RAGDOLLS || ALPHA_EDITOR
        if (hasFallen(object)) {
#if ALPHA_HAS_DYNAMIC_NAVIGATION
            npc.crossing.enabled = false;
#endif
            npc.mode = Mode::Idle;
            npc.velocity = {};
            route.clear();
            return {};
        }
#endif
        Blocking blockers{queries, mesh ? stepLift() : 0.f};
        Physics::NavObstaclePolicy<decltype(blockers)> policy{blockers, self.radius, self.height,
                                                              {npc.obstacles, self.id}};
#if ALPHA_HAS_DYNAMIC_NAVIGATION
        if (npc.crossing.enabled) {
            if (canTraverse(npc, mesh)) return traverse(npc, pose, dt, policy);
            npc.crossing.enabled = false;
        }
#endif
#if ALPHA_HAS_ADAPTIVE_UPDATE
        const bool deferred = overBudget || AdaptiveUpdate::deferred<&AdaptiveUpdate::npc>(object) != nullptr;
#else
        const bool deferred = overBudget;
#endif
        observe(npc, self, pose.rotation.y, dt, queries, deferred);
        typename Decision::Destination target;
        if (!Decision::chooseDestination(npc, patrol, dt, target)) {
            route.clear();
            return {};
        }
        auto& [goal, speed, stop] = target;
        auto blocked = [&]() -> Status {
            npc.mode = Mode::Blocked;
            route.clear();
            route.goal = goal;
            route.retry = .25f;
            return {};
        };
        Vec3 start = pose.position;
        if constexpr (Navigable) {
            if (!mesh->ground<dynamic>(start, .5f, start.y) ||
                !mesh->ground<dynamic>(goal, npc.focus ? std::max(2.f, npc.height) : .5f, goal.y)) return blocked();
        } else goal.y = start.y;
        auto delta = sub(goal, start);
        const float remaining = mesh ? length(delta) : planar(delta);
        if (remaining <= stop + epsilon) {
            if (npc.focus) face(pose, route, delta);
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
        Vec3 waypoint = goal;
        if constexpr (Navigable) {
            switch (plan(*mesh, route, start, goal, dt, overBudget, policy)) {
            case Leg::Ready: break;
            case Leg::Queued: npc.mode = Mode::Planning; return {};
            case Leg::Retry: npc.mode = Mode::Blocked; return {};
            case Leg::Blocked: return blocked();
            case Leg::Capacity: return fail("NPC navigation capacity exceeded");
#if ALPHA_HAS_DYNAMIC_NAVIGATION
            case Leg::Crossing:
                npc.crossing = mesh->links()[route.link].link.oriented(route.reverse);
                npc.elapsed = 0;
                route.clear();
                return traverse(npc, pose, dt, policy);
#endif
            }
            waypoint = route.steps[route.next];
        } else {
            route.steps[0] = goal;
            route.next = 0;
            route.count = 1;
        }
        auto heading = mesh ? sub(waypoint, start) : delta;
        heading.y = 0;
        const float distance = mesh ? planar(heading) : remaining;
        if (distance <= epsilon) return blocked();
        const auto desired = !heading.z ? Vec3{heading.x < 0 ? -speed : speed, 0, 0} :
                             !heading.x ? Vec3{0, 0, heading.z < 0 ? -speed : speed} :
                             mul(heading, speed / distance);
        // A distant patrol needs an exact sweep this step, but can wait
        // for its next decision to predict and sample alternative routes.
        // Never defer an observed threat solely because of camera distance.
        const bool simple = overBudget || (deferred && !npc.focus);
        reduced_ += simple;
        Avoidance avoidance{simple ? dt : std::max(npc.horizon, dt), 0, npc.obstacles};
        const auto steering = avoid(self, desired, speed, avoidance, simple, range, queries,
                                    [&] { return mesh ? blockers.lift : stepLift(); });
        if (simple && !steering.safeTime) {
            // Only the direct stride was checked. A full decision can still
            // avoid this obstacle without discarding the route or retrying A*.
            npc.mode = Mode::Blocked;
            return {};
        }
        const float limit = std::max(0.f, std::min(distance, remaining - stop));
        if (!advance<Navigable>(pose, route, npc.velocity, motorVelocity, {start, dt, speed, limit},
                                steering, mesh, policy)) return blocked();
        return {};
    }

    // Scenes without a mesh provider need no A* code or path scratch.
    // Make this explicit even when the optimizer cannot inline move().
    template<bool Navigable = true>
    Status simulate(auto& runtime, const Mesh* source, float dt, const auto& queries) {
        const auto* mesh = Navigable ? source : nullptr;
#if !ALPHA_PS1
        auto setup = FrameProfiler::zone(runtime, "AI", "Navigation and spatial index");
#endif
        const detail::StepDeadline deadline(microsecondsPerStep);
#if ALPHA_HAS_DYNAMIC_NAVIGATION
        Mesh view(std::span<const Physics::NavTriangle>{});
#endif
        const auto* geometry = mesh ? mesh->triangles().data() : nullptr;
        const auto cells = mesh ? mesh->triangleCount() : 0;
        if (population_->geometry != geometry || population_->cells != cells) {
            clearRoutes();
            population_->geometry = geometry;
            population_->cells = unsigned(cells);
        }
        if constexpr (Navigable) {
            if (mesh->triangleCount() > Triangles) return fail("NPC navigation capacity exceeded");
            const auto count = unsigned(mesh->triangleCount());
            unsigned capacity = count * 2;
#if ALPHA_HAS_DYNAMIC_NAVIGATION
            if (navigation_ || mesh->overlay()) {
                if (!reserveNavigation()) return fail("Cannot reserve NPC navigation");
                view = *mesh;
                auto changed = [&](const SpatialBounds* box, unsigned link) { invalidateRoutes(box, link); };
                if (auto s = navigation_->update(runtime, view, changed); !s) return s;
                mesh = &view;
                capacity += std::min(count, unsigned(mesh->links().size()));
            }
#endif
            if (!visits_.ensure(count) || !path_.ensure(capacity) || !shared_.ensure(std::min(Actors, 8u)))
                return fail("Cannot reserve NPC path workspace");
        }
        // Snapshot perception and neighbour motion before moving anyone.
        population_->crowd.prepare(activeCount_, stimulusCount_);
#if !ALPHA_PS1
        setup.finish();
        auto steering = FrameProfiler::zone(runtime, "AI", "Perception, planning and steering");
#endif
        // Resume with the first waiting planner. Under continuous demand
        // a full budget advances the queue by a full batch, not one actor.
        unsigned i = first_ < activeCount_ ? first_ : 0;
        unsigned waiting = activeCount_;
        NeighbourRange range;
        for (unsigned n = 0; n < activeCount_; ++n) {
            auto& member = population_->members[population_->active[i]];
            auto* object = runtime.findObject(member.id);
            const bool reduced = deadline.expired(n) || (n && n >= decisionsPerStep);
            if (reduced && waiting == activeCount_) waiting = i;
            if (auto s = move<Navigable>(*object, population_->crowd.agents[i], member.route, mesh, dt, queries, reduced, range); !s)
                return s;
            if (mesh && plansPerStep && waiting == activeCount_ &&
                object->template getComponent<Npc>()->mode == Npc::Mode::Planning)
                waiting = i;
            if (++i == activeCount_) i = 0;
        }
        first_ = waiting < activeCount_ ? waiting : (i + 1 == activeCount_ ? 0 : i + 1);
        return {};
    }

    Status run(auto& runtime, auto& scenes, float dt, const auto& queries) {
        if constexpr (requires { scenes.world.navigation(); }) {
            auto& world = scenes.world;
            const auto usage = world.usage();
            if (usage.budget) {
                if (map_ != &world || level_ != scenes.revision() || loaded_ != usage.loaded || evicted_ != usage.evicted) {
                    [[maybe_unused]] const bool same = map_ == &world && level_ == scenes.revision();
                    map_ = nullptr;
                    auto count = world.navigation();
                    if (!count) return fail(count.error());
                    if (*count > Triangles) return fail("NPC navigation capacity exceeded");
                    [[maybe_unused]] const bool reuse = same && *count <= triangles_.values.size();
                    if (!triangles_.ensure(*count)) return fail("Cannot reserve resident NPC navigation");
                    bool refreshed{};
#if ALPHA_HAS_DYNAMIC_NAVIGATION
                    if constexpr (requires { world.navigationSlots; world.refreshNavigation(triangles_.values, {}); }) {
                        if (navigation_) {
                            if (auto s = navigation_->refresh(world, triangles_.values, reuse); !s) return s;
                            refreshed = true;
                        }
                    }
#endif
                    if (!refreshed && *count)
                        if (auto result = world.navigation(triangles_.values); !result) return fail(result.error());
                    triangleCount_ = *count;
                    loaded_ = usage.loaded;
                    evicted_ = usage.evicted;
                    level_ = scenes.revision();
                    map_ = &world;
#if ALPHA_HAS_DYNAMIC_NAVIGATION
                    if (navigation_) navigation_->invalidate();
#endif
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
        } else return simulate<false>(runtime, nullptr, dt, queries);
    }

  public:
    NpcSystem() = default;
    NpcSystem(const NpcSystem&) = delete;
    NpcSystem& operator=(const NpcSystem&) = delete;
    ~NpcSystem() {
#if ALPHA_HAS_DYNAMIC_NAVIGATION
        if (navigation_) navigation_->~Navigation();
        detail::sceneArena().release(navigation_);
#endif
        detail::sceneArena().release(population_);
    }

    unsigned plansPerStep{Actors <= 16 ? 2u : 8u};
    // Keep time limits opt-in: fixed-count budgets are reproducible in
    // recordings and lockstep sessions. One full decision is guaranteed.
    unsigned decisionsPerStep{Actors}, microsecondsPerStep{};
    unsigned plans() const { return plans_; }
    unsigned reusedRoutes() const { return reused_; }
    unsigned reducedDecisions() const { return reduced_; }
    unsigned queuedPlans() const { return queued_; }
    unsigned rebuiltTriangles() const {
#if ALPHA_HAS_DYNAMIC_NAVIGATION
        return navigation_ ? navigation_->touched + navigation_->generated : 0;
#else
        return 0;
#endif
    }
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
