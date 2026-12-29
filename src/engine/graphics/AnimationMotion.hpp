#pragma once
#include <Alpha/Engine/Animation.hpp>

namespace Alpha::Engine::Animation {
inline bool changeState(const auto& asset, Player& player, std::span<Pose> pose,
                        std::span<const float> inputs) {
    if (pose.size() < asset.bones.size() || asset.duration(player.target) <= 0) return false;
    for (const auto& edge : asset.transitions) {
        if (edge.from != player.target) continue;
        if (edge.trigger == Trigger::Finished) {
            if (player.playing) continue;
        } else {
            if (edge.input >= inputs.size() || !std::isfinite(inputs[edge.input])) return false;
            if (edge.trigger == Trigger::Above ? inputs[edge.input] <= edge.threshold :
                                                inputs[edge.input] >= edge.threshold) continue;
        }
        if (asset.duration(edge.to) <= 0 || !(edge.fade >= 0)) return false;
        player.play(edge.to, pose.first(asset.bones.size()), edge.fade);
        break;
    }
    return true;
}

// Integrate authored translation over the unwrapped time interval, including reverse playback.
inline bool displacement(const auto& asset, Target target, unsigned bone, float begin, float end,
                         std::span<const float> inputs, Vec3& result) {
    const float length = asset.duration(target);
    if (bone >= asset.bones.size() || !(length > 0) || !std::isfinite(begin) || !std::isfinite(end)) return false;
    Vec3 sum{};
    auto accumulate = [&](unsigned index, float weight) {
        const auto& clip = asset.clips[index];
        auto at = [&](const auto& keys, float t) {
            if (!target.tree && t >= 0 && t < length) return evaluate(keys,t);
            float unit = t / length;
            if (!clip.loop && !target.tree) return evaluate(keys, std::clamp(unit,0.f,1.f) * clip.duration);
            const float loops = std::floor(unit);
            return loops * (keys.back().value - keys.front().value) + evaluate(keys, (unit-loops)*clip.duration);
        };
        for (const auto& track : clip.tracks) {
            if (track.bone != bone || track.channel > Channel::Z) continue;
            if (track.keys.empty()) return false;
            // A linear stride spanning the whole looping clip has constant
            // velocity, including reverse motion and multiple loop wraps.
            const auto& keys = track.keys;
            const bool stride = (clip.loop || target.tree) && keys.size()==2 &&
                keys.front().curve==Curve::Linear && keys.front().time==0 && keys.back().time==clip.duration;
            const float value = weight * (stride ? (end-begin)/length * (keys.back().value-keys.front().value)
                                                 : at(keys,end) - at(keys,begin));
            if (!std::isfinite(value)) return false;
            (track.channel == Channel::X ? sum.x : track.channel == Channel::Y ? sum.y : sum.z) += value;
        }
        return true;
    };
    if (!weights(asset,target,inputs,accumulate)) return false;
    result = sum;
    return true;
}

struct Controller {
    Player player;
    Vec3 delta{};
    template<bool FollowTransitions = true>
    bool update(const auto& asset, float dt, std::span<Pose> pose, std::span<const float> inputs = {},
                const Matrix& root = {}) {
        delta = {};
        if (!(dt >= 0) || !std::isfinite(dt) || !std::isfinite(player.speed) ||
            (FollowTransitions && !changeState(asset,player,pose,inputs))) return false;
        const int joint = asset.motionRoot;
        if (joint >= 0 && player.playing &&
            !displacement(asset,player.target,unsigned(joint),player.time,
                          player.time + dt * player.speed,inputs,delta)) return false;
        if (!player.update(asset,dt,pose,inputs,root)) return false;
        if (joint < 0) return true;
        if (unsigned(joint) >= asset.bones.size()) return false;
        const auto& bone = asset.bones[joint];
        const auto& frame = bone.parent < 0 ? root : pose[bone.parent].world;
        delta = frame.direction(delta);
        pose[joint].local.position = bone.bind.position;
        return compose(asset,pose,root);
    }
};

namespace motion {
inline float horizontal(Vec3 v) {
    if (!v.z) return std::abs(v.x);
    if (!v.x) return std::abs(v.z);
    return std::sqrt(v.x * v.x + v.z * v.z);
}
inline float dot(Vec3 a, Vec3 b) { return a.x*b.x + a.y*b.y + a.z*b.z; }
inline Vec3 cross(Vec3 a, Vec3 b) {
    return {a.y*b.z-a.z*b.y, a.z*b.x-a.x*b.z, a.x*b.y-a.y*b.x};
}
inline Vec3 sub(Vec3 a, Vec3 b) { return {a.x-b.x,a.y-b.y,a.z-b.z}; }
inline Vec3 scale(Vec3 v, float f) { return {v.x*f,v.y*f,v.z*f}; }
inline Vec3 unit(Vec3 v) {
    auto n = dot(v,v);
    return n > 1e-14f ? scale(v, 1.f/std::sqrt(n)) : Vec3{};
}
inline Vec3 euler(const Matrix& m) {
    constexpr float degrees = 57.295779513f;
    auto cy = std::sqrt(m.x.x*m.x.x+m.x.y*m.x.y);
    return {degrees*(cy > 1e-6f ? std::atan2(m.y.z,m.z.z) : std::atan2(-m.z.y,m.y.y)),
            degrees*std::atan2(-m.x.z,cy), cy > 1e-6f ? degrees*std::atan2(m.x.y,m.x.x) : 0.f};
}
inline bool aim(Transform& local,Vec3 a,Vec3 b,bool spatial,bool bend=false) {
    a = unit(a);
    b = unit(b);
    if (bend) b = spatial ? unit(cross(a,std::abs(a.x) > .9f ? Vec3{0,1,0} : Vec3{1,0,0})) :
                               Vec3{-a.y,a.x,0};
    if (!dot(a,a) || !dot(b,b)) return false;
    float c = std::clamp(dot(a,b),-1.f,1.f);
    Vec3 axis = cross(a,b);
    if (dot(axis,axis) < 1e-12f) {
        if (c >= 0) return false;
        axis = spatial ? unit(cross(a,std::abs(a.x) > .9f ? Vec3{0,1,0} : Vec3{1,0,0})) : Vec3{0,0,1};
        c = -1;
    } else axis = unit(axis);
    const float s = std::sqrt(std::max(0.f,1.f-c*c));
    auto rotate = [&](Vec3 v) {
        auto t = cross(axis,v);
        float f = dot(axis,v)*(1-c);
        return Vec3{v.x*c+t.x*s+axis.x*f, v.y*c+t.y*s+axis.y*f, v.z*c+t.z*s+axis.z*f};
    };
    auto m = Matrix::from({{},local.rotation});
    local.rotation = euler({rotate(m.x),rotate(m.y),rotate(m.z)});
    return true;
}
}

// A bounded CCD solve. The effector is the end of the selected bone on its local +X axis.
struct IK {
    unsigned tip{}, chain{2}, iterations{10};
    Vec3 goal{};
    float tolerance{.001f};
    bool solve(const auto& rig, std::span<Pose> pose, const Matrix& root = {}) const {
        using namespace motion;
        if (tip >= rig.bones.size() || !chain || !iterations || iterations > 64 ||
            !std::isfinite(dot(goal,goal)) || !compose(rig,pose,root)) return false;
        for (unsigned iteration = 0; iteration < iterations; ++iteration) {
            int joint = int(tip);
            for (unsigned n = 0; n < chain && joint >= 0; ++n) {
                Vec3 end = pose[tip].world.point({rig.bones[tip].length,0,0});
                if (dot(sub(end,goal),sub(end,goal)) <= tolerance*tolerance) return true;
                auto& local = pose[joint].local;
                int parent = rig.bones[joint].parent;
                const auto& base = parent < 0 ? root : pose[parent].world;
                Vec3 a,b;
                if (!base.local(end,a) || !base.local(goal,b)) return false;
                a = sub(a,local.position);
                b = sub(b,local.position);
                if (!rig.spatial) a.z = b.z = 0;
                // Avoid a stationary straight chain when an in-line target is closer than full reach.
                const bool bend = n == 0 && !iteration && chain > 1 && parent >= 0 && dot(a,b) > 0 &&
                                  dot(a,a) > dot(b,b) && dot(cross(a,b),cross(a,b)) < 1e-12f;
                joint = parent;
                if (!aim(local,a,b,rig.spatial,bend)) continue;
                if (!compose(rig,pose,root)) return false;
            }
        }
        return true;
    }
};
}
