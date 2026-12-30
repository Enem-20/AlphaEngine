#pragma once

#include <Alpha/Contracts/Transform.hpp>
#include <Alpha/Engine/AnimationLayers.hpp>
#if ALPHA_PS1
#include <Alpha/Engine/FixedMath.hpp>
#endif
#include <algorithm>
#include <cmath>
#include <span>
#include <string_view>

namespace Alpha::Engine::Animation {
namespace scalar {
inline bool zero(float value) noexcept {
#if ALPHA_PS1
    return !(std::bit_cast<unsigned>(value) << 1);
#else
    return value == 0;
#endif
}
inline bool one(float value) noexcept {
#if ALPHA_PS1
    return std::bit_cast<unsigned>(value) == std::bit_cast<unsigned>(1.f);
#else
    return value == 1;
#endif
}
}
enum class Channel { X, Y, Z, Pitch, Yaw, Roll, ScaleX, ScaleY, ScaleZ };
enum class Curve { Step, Linear, Smooth, Hermite };

struct Key {
    float time{}, value{};
    Curve curve{Curve::Smooth};
    float inSlope{}, outSlope{};
};
struct Target {
    unsigned index{};
    bool tree{};
    bool operator==(const Target&) const = default;
};
struct Branch {
    float threshold{};
    Target target{};
};
enum class Trigger { Above, Below, Finished };
struct Foot {
    unsigned bone{}, chain{2};
    float reach{.45f}, clearance{}, weight{1};
    int input{-1};
};
struct Body {
    unsigned bone{};
    float weight{1}, stiffness{12}, damping{3}, radius{.05f};
    int input{-1};
};
struct Transition {
    Target from{}, to{};
    Trigger trigger{};
    unsigned input{};
    float threshold{}, fade{.2f};
};

template<class Name, template<class> class List>
struct Library {
    struct Bone {
        Name name;
        int parent{-1};
        Transform bind{};
        float length{1};
    };
    struct Track {
        unsigned bone{};
        Channel channel{};
        List<Key> keys;
    };
    struct Clip {
        Name name;
        float duration{1};
        bool loop{true};
        List<Track> tracks;
    };
    struct Blend {
        Name name;
        float duration{1};
        float value{};
        List<Branch> branches;
    };
    bool spatial{};
    unsigned fps{30};
    List<Bone> bones;
    List<Clip> clips;
    List<Blend> blends;
    List<Transition> transitions{};
    int motionRoot{-1};
    Name skinSource{};
    List<Layer> layers{};
    List<Foot> feet{};
    List<Body> bodies{};

    int bone(std::string_view name) const {
        for (unsigned i = 0; i < bones.size(); ++i)
            if (bones[i].name == name) return int(i);
        return -1;
    }
    bool find(std::string_view name, Target& result) const {
        for (unsigned i = 0; i < clips.size(); ++i)
            if (clips[i].name == name) {
                result = {i};
                return true;
            }
        for (unsigned i = 0; i < blends.size(); ++i)
            if (blends[i].name == name) {
                result = {i, true};
                return true;
            }
        return false;
    }
    float duration(Target target) const {
        if (target.tree) return target.index < blends.size() ? blends[target.index].duration : 0;
        return target.index < clips.size() ? clips[target.index].duration : 0;
    }
};
template<class T> using Slice = std::span<const T>;
using Rig = Library<std::string_view, Slice>;

inline float& component(Transform& value, Channel field) {
    switch (field) {
    case Channel::X: return value.position.x;
    case Channel::Y: return value.position.y;
    case Channel::Z: return value.position.z;
    case Channel::Pitch: return value.rotation.x;
    case Channel::Yaw: return value.rotation.y;
    case Channel::Roll: return value.rotation.z;
    case Channel::ScaleX: return value.scale.x;
    case Channel::ScaleY: return value.scale.y;
    default: return value.scale.z;
    }
}

inline float evaluate(std::span<const Key> keys, float time) {
    if (keys.empty()) return 0;
    if (time <= keys.front().time) return keys.front().value;
    if (time >= keys.back().time) return keys.back().value;
    std::size_t first = 0, last = keys.size() - 1;
    while (last > first + 1) {
        auto mid = (first + last) / 2;
        if (time < keys[mid].time) last = mid;
        else first = mid;
    }
    const auto& a = keys[first];
    const auto& b = keys[last];
    if (a.curve == Curve::Step || b.time <= a.time) return a.value;
    const float dt = b.time - a.time, t = (time - a.time) / dt;
    if (a.curve == Curve::Linear) return a.value + (b.value - a.value) * t;
    float value = a.value + (b.value - a.value) * t * t * (3 - 2 * t);
    if (a.curve == Curve::Hermite)
        value += dt * t * (1 - t) * ((1 - t) * a.outSlope - t * b.inSlope);
    return value;
}

inline Transform interpolate(const Transform& a, const Transform& b, float t) {
    if (t <= 0) return a;
    if (t >= 1) return b;
    auto linear = [=](Vec3 a, Vec3 b) -> Vec3 {
        return {a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, a.z + (b.z - a.z) * t};
    };
    auto angle = [=](float a, float b) {
        float delta = b - a;
        if (std::abs(delta) > 180.f) {
            delta = std::fmod(delta, 360.f);
            if (delta > 180.f) delta -= 360.f;
            if (delta < -180.f) delta += 360.f;
        }
        return a + delta * t;
    };
    const auto x = a.rotation, y = b.rotation;
    return {linear(a.position, b.position),
            {angle(x.x, y.x), angle(x.y, y.y), angle(x.z, y.z)}, linear(a.scale, b.scale)};
}

struct Matrix {
    Vec3 x{1,0,0}, y{0,1,0}, z{0,0,1}, origin{};
    bool translationOnly() const {
#if ALPHA_PS1
        auto bits = [](float value) { return std::bit_cast<unsigned>(value); };
        constexpr auto one = std::bit_cast<unsigned>(1.f);
        return !((bits(x.x)^one) | (bits(y.y)^one) | (bits(z.z)^one) |
                 ((bits(x.y) | bits(x.z) | bits(y.x) | bits(y.z) | bits(z.x) | bits(z.y)) << 1));
#else
        return x.x==1 && y.y==1 && z.z==1 && !x.y && !x.z && !y.x && !y.z && !z.x && !z.y;
#endif
    }
    Vec3 direction(Vec3 v) const {
#if ALPHA_PS1
        // A single authored stride needs only the corresponding column.
        if (!v.y && !v.z) return {x.x * v.x, x.y * v.x, x.z * v.x};
        if (!v.y && !v.x) return {z.x * v.z, z.y * v.z, z.z * v.z};
#endif
        return {x.x * v.x + y.x * v.y + z.x * v.z,
                x.y * v.x + y.y * v.y + z.y * v.z,
                x.z * v.x + y.z * v.y + z.z * v.z};
    }
    Vec3 point(Vec3 v) const {
        auto d = direction(v);
        return {origin.x + d.x, origin.y + d.y, origin.z + d.z};
    }
    Matrix child(const Matrix& b) const {
#if ALPHA_PS1
        // Avoid twelve software dot products for a translated bind or a joint
        // that inherits its complete orientation from its parent.
        if (b.translationOnly()) {
            if (scalar::zero(b.origin.x) && scalar::zero(b.origin.y) && scalar::zero(b.origin.z)) return *this;
            return {x,y,z,point(b.origin)};
        }
        if (translationOnly())
            return {b.x,b.y,b.z,{origin.x+b.origin.x,origin.y+b.origin.y,origin.z+b.origin.z}};
#endif
        return {direction(b.x), direction(b.y), direction(b.z), point(b.origin)};
    }
    static Matrix from(const Transform& pose) {
        constexpr float rad = .017453292519943295f;
        auto r = pose.rotation, s = pose.scale;
#if ALPHA_PS1
        if (scalar::zero(r.x) && scalar::zero(r.z)) {
            if (scalar::zero(r.y)) return {{s.x,0,0}, {0,s.y,0}, {0,0,s.z}, pose.position};
            const auto [sy, cy] = FixedMath::rotation(r.y * rad);
            if (scalar::one(s.x) && scalar::one(s.z)) return {{cy,0,-sy}, {0,s.y,0}, {sy,0,cy}, pose.position};
            return {{cy * s.x, 0, -sy * s.x}, {0, s.y, 0}, {sy * s.z, 0, cy * s.z}, pose.position};
        }
#endif
        float cz = r.z ? std::cos(r.z * rad) : 1, sz = r.z ? std::sin(r.z * rad) : 0;
        if (!r.x && !r.y)
            return {{cz * s.x, sz * s.x, 0}, {-sz * s.y, cz * s.y, 0}, {0, 0, s.z}, pose.position};
        float cy = std::cos(r.y * rad), sy = std::sin(r.y * rad);
        if (!r.x && !r.z)
            return {{cy * s.x, 0, -sy * s.x}, {0, s.y, 0}, {sy * s.z, 0, cy * s.z}, pose.position};
        float cx = std::cos(r.x * rad), sx = std::sin(r.x * rad);
        return {{cz * cy * s.x, sz * cy * s.x, -sy * s.x},
                {(cz * sy * sx - sz * cx) * s.y, (sz * sy * sx + cz * cx) * s.y, cy * sx * s.y},
                {(cz * sy * cx + sz * sx) * s.z, (sz * sy * cx - cz * sx) * s.z, cy * cx * s.z},
                pose.position};
    }
    bool local(Vec3 p, Vec3& result) const {
#if ALPHA_PS1
        if (translationOnly()) {
            result = {p.x-origin.x,p.y-origin.y,p.z-origin.z};
            return true;
        }
#endif
        auto det = [](Vec3 a, Vec3 b, Vec3 c) {
            return a.x * (b.y*c.z-b.z*c.y) + a.y * (b.z*c.x-b.x*c.z) + a.z * (b.x*c.y-b.y*c.x);
        };
        auto d = det(x,y,z);
        if (std::abs(d) < 1e-12f || !std::isfinite(d)) return false;
        Vec3 v{p.x-origin.x, p.y-origin.y, p.z-origin.z};
        result = {det(v,y,z)/d, det(x,v,z)/d, det(x,y,v)/d};
        return true;
    }
};

struct Pose {
    Transform local, sample, from;
    Matrix world;
};

struct Influence {
    unsigned bone{};
    float weight{};
    Vec3 local{};
};
inline bool skin(std::span<const Pose> pose, std::span<const Influence> weights, Vec3& vertex) {
    Vec3 sum{};
    float total{};
    for (const auto& item : weights) {
        if (item.bone >= pose.size() || item.weight < 0) return false;
        auto p = pose[item.bone].world.point(item.local);
        sum.x += p.x * item.weight;
        sum.y += p.y * item.weight;
        sum.z += p.z * item.weight;
        total += item.weight;
    }
    if (!(total > 0) || !std::isfinite(total)) return false;
    vertex = {sum.x/total, sum.y/total, sum.z/total};
    return true;
}

inline bool compose(const auto& rig, std::span<Pose> pose, const Matrix& root = {}) {
    if (pose.size() < rig.bones.size()) return false;
    for (unsigned i = 0; i < rig.bones.size(); ++i) {
        const int parent = rig.bones[i].parent;
        if (parent < -1 || parent >= int(i)) return false;
        const auto& base = parent < 0 ? root : pose[parent].world;
        pose[i].world = base.child(Matrix::from(pose[i].local));
    }
    return true;
}
inline bool bind(const auto& rig, std::span<Pose> pose, const Matrix& root = {}) {
    if (pose.size() < rig.bones.size()) return false;
    for (unsigned i = 0; i < rig.bones.size(); ++i) pose[i].local = rig.bones[i].bind;
    return compose(rig, pose, root);
}

inline bool weights(const auto& rig, Target target, std::span<const float> parameters,
                    auto&& apply, float strength = 1, unsigned depth = 0) {
    if (!target.tree) return target.index < rig.clips.size() && apply(target.index, strength);
    if (depth >= 8 || target.index >= rig.blends.size()) return false;
    const auto& blend = rig.blends[target.index];
    auto value = target.index < parameters.size() ? parameters[target.index] : blend.value;
    if (!std::isfinite(value) || blend.branches.empty()) return false;
    auto child = [&](const Branch& branch, float part) {
        if (branch.target.tree && branch.target.index >= target.index) return false;
        return weights(rig, branch.target, parameters, apply, strength * part, depth + 1);
    };
    auto& branches = blend.branches;
    if (value <= branches.front().threshold) return child(branches.front(), 1);
    for (unsigned i = 1; i < branches.size(); ++i) {
        auto& a = branches[i-1];
        auto& b = branches[i];
        if (value == b.threshold) return child(b, 1);
        if (value < b.threshold) {
            float t = (value - a.threshold) / (b.threshold - a.threshold);
            return child(a, 1-t) && child(b, t);
        }
    }
    return child(branches.back(), 1);
}

inline bool sample(const auto& rig, Target target, float time, std::span<Pose> pose,
                   std::span<const float> parameters = {}, float fade = 1, const Matrix& root = {}) {
    float seconds = rig.duration(target);
    if (!(seconds > 0) || pose.size() < rig.bones.size() || !std::isfinite(time)) return false;
    float total{};
    auto mix = [&](unsigned index, float weight) {
        if (!(weight > 0)) return true;
        const auto& clip = rig.clips[index];
        float t = target.tree ? time / seconds * clip.duration : time;
        for (unsigned i = 0; i < rig.bones.size(); ++i)
            pose[i].sample = rig.bones[i].bind;
        for (const auto& track : clip.tracks) {
            if (track.bone >= rig.bones.size() || track.keys.empty()) return false;
            component(pose[track.bone].sample, track.channel) = evaluate(track.keys, t);
        }
        const bool first = !total;
        total += weight;
        const float factor = first ? 1 : weight / total;
        for (unsigned i = 0; i < rig.bones.size(); ++i)
            pose[i].local = first ? pose[i].sample : interpolate(pose[i].local, pose[i].sample, factor);
        return true;
    };
    if (!weights(rig, target, parameters, mix) || !(total > 0)) return false;
    if (!rig.layers.empty() && !applyLayers(rig,time/seconds,pose,parameters)) return false;
    if (fade < 1) {
        float t = std::max(0.f, fade);
        t *= t * (3 - 2 * t);
        for (unsigned i = 0; i < rig.bones.size(); ++i)
            pose[i].local = interpolate(pose[i].from, pose[i].local, t);
    }
    return compose(rig, pose, root);
}

struct Player {
    Target target{};
    float time{}, speed{1}, elapsed{}, transition{};
    bool playing{true};
    void play(Target next, std::span<Pose> pose, float duration = 0) {
        target = next;
        transition = duration;
        if (duration > 0)
            for (auto& joint : pose) joint.from = joint.local;
        elapsed = time = 0;
        playing = true;
    }
    bool advance(const auto& rig, float dt, float* unwrapped = nullptr) {
        const float duration = rig.duration(target);
        if (!(duration > 0) || !std::isfinite(dt) || dt < 0) return false;
        if (playing) {
            time += scalar::one(speed) ? dt : dt * speed;
            if (unwrapped) *unwrapped = time;
            elapsed += dt;
            if (target.tree || rig.clips[target.index].loop) {
                if (time >= duration || time < 0) time = std::fmod(time, duration);
                if (time < 0) time += duration;
            } else if ((speed > 0 && time >= duration) || (speed < 0 && time <= 0)) {
                time = std::clamp(time, 0.f, duration);
                if (elapsed >= transition) playing = false;
            }
        }
        return std::isfinite(time);
    }
    bool update(const auto& rig, float dt, std::span<Pose> pose,
                std::span<const float> parameters = {}, const Matrix& root = {}) {
        return advance(rig, dt) &&
               sample(rig, target, time, pose, parameters, transition > 0 ? elapsed / transition : 1, root);
    }
};
}
