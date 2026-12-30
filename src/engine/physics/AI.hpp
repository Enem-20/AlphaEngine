#pragma once

#include <Alpha/Engine/PhysicsQueries.hpp>
#include <array>

namespace Alpha::Engine::AI {

// Numbered keys keep the board allocation-free. Slots contain only values so
// the board can be included directly in a script's serializable state.
template<unsigned Capacity> struct Blackboard {
    enum class Type : unsigned char { Empty, Flag, Id, Number, Position };
    struct Slot {
        std::uint64_t id{};
        Vec3 point{};
        Type type{};
    };
    std::array<Slot, Capacity> slots{};

    template<class T> static constexpr Type typeOf() {
        if constexpr (std::is_same_v<T, bool>) return Type::Flag;
        else if constexpr (std::is_same_v<T, std::uint64_t>) return Type::Id;
        else if constexpr (std::is_same_v<T, float>) return Type::Number;
        else {
            static_assert(std::is_same_v<T, Vec3>, "Blackboard values are bool, uint64_t, float or Vec3");
            return Type::Position;
        }
    }
    template<class T> bool set(unsigned key, T value) {
        if (key >= Capacity) return false;
        auto& slot = slots[key];
        constexpr auto type = typeOf<T>();
        if (slot.type != Type::Empty && slot.type != type) return false;
        if constexpr (type == Type::Position) {
            if (!Physics::query::finite(value)) return false;
            slot.point = value;
        } else if constexpr (type == Type::Number) {
            if (!std::isfinite(value)) return false;
            slot.point.x = value;
        } else slot.id = value;
        slot.type = type;
        return true;
    }
    template<class T> bool get(unsigned key, T& value) const {
        constexpr auto type = typeOf<T>();
        if (key >= Capacity || slots[key].type != type) return false;
        const auto& slot = slots[key];
        if constexpr (type == Type::Position) value = slot.point;
        else if constexpr (type == Type::Number) value = slot.point.x;
        else value = T(slot.id);
        return true;
    }
    bool erase(unsigned key) {
        if (key >= Capacity || slots[key].type == Type::Empty) return false;
        slots[key] = {};
        return true;
    }
};

enum class Decision : unsigned char { Success, Failure, Running, Invalid };
struct Node {
    enum Kind : unsigned char { Task, Sequence, Selector, Invert, ReactiveSequence, ReactiveSelector };
    Kind kind;
    unsigned short value; // Action/condition ID for Task, direct child count otherwise.
};
struct BehaviorState {
    static constexpr unsigned idle = ~0u;
    unsigned running{idle};
};

// Preorder program, shared by all agents. Precompute subtree boundaries once
// so ticking needs no stack or heap and visits each task at most once.
template<std::size_t N> class BehaviorTree {
    static_assert(N > 0 && N <= 65535);
    struct Instruction {
        Node node{};
        unsigned short parent{}, end{};
    };
    std::array<Instruction, N> code_{};
    bool valid_{};
    struct Ignore { void operator()(unsigned) const {} };

  public:
    constexpr explicit BehaviorTree(const Node (&nodes)[N]) {
        unsigned short remaining[N]{};
        unsigned short parent = N;
        for (unsigned i = 0; i < N; ++i) {
            auto node = nodes[i];
            if ((i && parent == N) || node.kind > Node::ReactiveSelector) return;
            if (parent != N) --remaining[parent];
            code_[i] = {node, parent, static_cast<unsigned short>(i + 1)};
            if (node.kind != Node::Task) {
                if (!node.value || (node.kind == Node::Invert && node.value != 1)) return;
                remaining[i] = node.value;
                parent = static_cast<unsigned short>(i);
            } else while (parent != N && !remaining[parent]) {
                code_[parent].end = static_cast<unsigned short>(i + 1);
                parent = code_[parent].parent;
            }
        }
        valid_ = parent == N;
    }
    constexpr bool valid() const { return valid_; }

    template<class Run, class Abort = Ignore>
    Decision tick(BehaviorState& state, Run&& run, Abort abort = {}) const {
        using enum Decision;
        auto previous = state.running;
        state.running = BehaviorState::idle;
        if (!valid_ || (previous != BehaviorState::idle && (previous >= N || code_[previous].node.kind != Node::Task)))
            return Invalid;
        unsigned i = 0;
        for (;;) {
            const auto node = code_[i].node;
            if (node.kind != Node::Task) {
                const bool memory = node.kind == Node::Sequence || node.kind == Node::Selector;
                const bool resume = memory && previous > i && previous < code_[i].end;
                ++i;
                if (resume) while (code_[i].end <= previous) i = code_[i].end;
                continue;
            }
            auto result = run(node.value, i == previous);
            if (i == previous) previous = BehaviorState::idle;
            if (result == Running || result == Invalid) {
                if (previous != BehaviorState::idle) abort(code_[previous].node.value);
                if (result == Running) state.running = i;
                return result;
            }
            // Propagate a terminal result until a sibling must run.
            for (;;) {
                unsigned parent = code_[i].parent;
                if (parent == N) {
                    if (previous != BehaviorState::idle) abort(code_[previous].node.value);
                    return result;
                }
                const auto kind = code_[parent].node.kind;
                if (kind == Node::Invert) result = result == Success ? Failure : Success;
                else {
                    const bool sequence = kind == Node::Sequence || kind == Node::ReactiveSequence;
                    if (sequence == (result == Success) && code_[i].end < code_[parent].end) {
                        i = code_[i].end;
                        break;
                    }
                }
                i = parent;
            }
        }
    }
};

struct Stimulus {
    std::uint64_t id{};
    Vec3 position{};
    float noise{}; // Audible radius in scene units. Zero means silent.
    unsigned layer{1};
};
struct Observation {
    enum Sense : unsigned char { None, Memory, Sound, Sight };
    std::uint64_t id{};
    Vec3 position{};
    float age{};
    Sense sense{};
    explicit operator bool() const { return sense != None; }
};

struct Perception {
    float sight{20}, minDot{.5f}, hearing{10}, remember{2};
    unsigned targets{~0u}, occluders{~0u};

    // Supply a local candidate list, e.g. from the spatial index. Prefer
    // visible targets to sounds, then shortest distance and lowest stable ID.
    template<unsigned D, bool Indexed>
    Observation update(const Physics::PhysicsQueries<D, Indexed>& world, std::uint64_t self,
                       Vec3 eye, Vec3 forward, std::span<const Stimulus> candidates,
                       Observation last = {}, float dt = 0) const {
        return updateLocal(world, self, eye, forward, candidates, last, dt);
    }

    // An indexed selection can reference the original snapshot directly.
    template<unsigned D, bool Indexed>
    Observation updateLocal(const Physics::PhysicsQueries<D, Indexed>& world, std::uint64_t self,
                            Vec3 eye, Vec3 forward, const auto& candidates,
                            Observation last = {}, float dt = 0) const {
        using namespace Physics::query;
        auto project = [](Vec3 p) { return space(point<D>(p)); };
        eye = project(eye);
        forward = project(forward);
        const float norm = length(forward);
        if (!finite(eye) || !std::isfinite(norm) || !(dt >= 0 && std::isfinite(dt)) ||
            !(minDot >= -1 && minDot <= 1 && sight >= 0 && hearing >= 0 && remember >= 0)) return {};
        Observation best;
        float nearest{};
        for (std::size_t i = 0; i < candidates.size(); ++i) {
            const auto& target = candidates[i];
            if (!target.id || target.id == self || !(target.layer & targets)) continue;
            auto p = project(target.position);
            auto delta = sub(p, eye);
            auto distance = length(delta);
            if (!std::isfinite(distance)) continue;
            auto sense = Observation::None;
            if (sight > 0 && distance <= sight && norm > 0 && dot(delta, forward) >= minDot * norm * distance) {
                auto hit = world.raycast(point<D>(eye), point<D>(delta), {occluders, self});
                if (!hit || hit.id == target.id) sense = Observation::Sight;
            }
            if (sense == Observation::None && target.noise > 0 && hearing > 0 &&
                distance <= hearing && distance <= target.noise)
                sense = Observation::Sound;
            if (sense == Observation::None || sense < best.sense) continue;
            if (sense == best.sense && (distance > nearest || (distance == nearest && target.id >= best.id))) continue;
            best = {target.id, p, 0, sense};
            nearest = distance;
        }
        if (best || !last || !(last.age >= 0 && last.age + dt < remember)) return best;
        last.age += dt;
        last.sense = Observation::Memory;
        return last;
    }
};

struct Agent {
    std::uint64_t id{};
    Vec3 position{}, velocity{};
    float radius{.3f}, height{1.8f};
};
struct Steering {
    Vec3 velocity{};
    float safeTime{};
    bool blocked{}; // Even the best sampled velocity conflicts within the horizon.
};

struct Avoidance {
    float horizon{1}, clearance{.05f};
    unsigned obstacles{~0u};

    // Motion is planar (XY in 2D, XZ in 3D). Cast against the static world
    // and predict moving neighbours separately using relative velocities.
    template<unsigned D, bool Indexed>
    Steering steer(const Physics::PhysicsQueries<D, Indexed>& world, const Agent& self,
                   Vec3 desired, std::span<const Agent> neighbours = {}) const {
        return steerLocal(world, self, desired, neighbours);
    }

    template<unsigned D, bool Indexed>
    Steering steerLocal(const Physics::PhysicsQueries<D, Indexed>& world, const Agent& self,
                        Vec3 desired, const auto& neighbours, bool sampleAlternatives = true) const {
        using namespace Physics::query;
        auto plane = [](Vec3 v) {
            if constexpr (D == 2) v.z = 0;
            else v.y = 0;
            return v;
        };
        desired = plane(desired);
        const auto speed = length(desired);
        if (!(horizon > 0 && std::isfinite(horizon) && clearance >= 0 && self.radius >= 0 && self.height >= 0 &&
              std::isfinite(clearance + self.radius + self.height) && finite(self.position) &&
              std::isfinite(speed * horizon))) return {{}, 0, true};
        auto freeTime = [&](Vec3 v) {
            float time = horizon;
            const auto radius = self.radius + clearance;
            const auto height = D == 2 ? 0.f : self.height + 2 * clearance;
            auto hit = world.capsuleCast(point<D>(self.position), point<D>(mul(v, horizon)),
                                         radius, height, {obstacles, self.id}, true);
            if (hit) {
                float magnitude = length(v);
                if (!magnitude || !hit.distance) return 0.f;
                time = std::min(time, hit.distance / magnitude);
            }
            for (std::size_t i = 0; i < neighbours.size(); ++i) {
                const auto& other = neighbours[i];
                if (self.id && other.id == self.id) continue;
                if (!(other.radius >= 0 && other.height >= 0 && finite(other.position) && finite(other.velocity)))
                    continue;
                if constexpr (D == 3)
                    if (std::abs(other.position.y - self.position.y) >
                        .5f * (self.height + other.height) + clearance) continue;
                auto p = plane(sub(other.position, self.position));
                auto relative = sub(v, plane(other.velocity));
                float approach = dot(p, relative);
                float r = radius + other.radius;
                float gap = dot(p, p) - r * r;
                if (gap <= 0) {
                    if (approach > 0 || (approach == 0 && gap < 0 && dot(relative, relative) == 0)) return 0.f;
                    continue;
                }
                if (approach <= 0) continue;
                float discriminant = approach * approach - dot(relative, relative) * gap;
                if (discriminant < 0) continue;
                time = std::min(time, gap / (approach + std::sqrt(discriminant)));
            }
            return time;
        };

        Steering best{desired, freeTime(desired)};
        if (best.safeTime >= horizon) return best;
        best.blocked = true;
        // A reduced decision still sweeps the requested stride. It can
        // shorten the movement, but never bypass a collider or a neighbour.
        if (!sampleAlternatives) {
            if (!best.safeTime) best.velocity = {};
            return best;
        }
        float cost = 0;
        auto consider = [&](Vec3 v) {
            auto error = sub(v, desired);
            auto penalty = dot(error, error);
            if (!best.blocked && penalty >= cost) return;
            auto time = freeTime(v);
            if (time < best.safeTime || (time == best.safeTime && penalty >= cost)) return;
            best = {v, time, time < horizon};
            cost = penalty;
        };
        if (speed > 0) {
            const Vec3 side = D == 2 ? Vec3{desired.y, -desired.x, 0} : Vec3{desired.z, 0, -desired.x};
            constexpr float fan[][2]{{.8660254f,.5f}, {.5f,.8660254f}, {0,1}, {-.5f,.8660254f}};
            for (float scale : {1.f, .5f}) {
                if (scale < 1) consider(mul(desired, scale));
                for (auto& angle : fan) {
                    auto forward = mul(desired, angle[0] * scale), offset = mul(side, angle[1] * scale);
                    consider(add(forward, offset));
                    consider(sub(forward, offset));
                }
            }
            consider(mul(desired, -1));
            consider({});
        }
        if (best.safeTime == 0) best.velocity = {};
        return best;
    }
};
} // namespace Alpha::Engine::AI
