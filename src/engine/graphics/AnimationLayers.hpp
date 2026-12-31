#pragma once
#include <algorithm>
#include <cmath>
#include <span>

namespace Alpha::Engine::Animation {
// Masked tracks are evaluated at the base state's normalised time. A negative
// input means a constant weight. Zero does not need a separate disabled flag.
struct Layer {
    unsigned bone{}, clip{};
    float weight{1};
    int input{-1};
    bool additive{}, children{true};
};

inline float influence(float weight, int input, std::span<const float> values) {
    if (input < 0) return weight;
    return unsigned(input) < values.size() ? weight*std::clamp(values[input],0.f,1.f) : 0.f;
}

inline bool applyLayers(const auto& rig, float phase, auto pose, std::span<const float> inputs) {
    for (const auto& layer : rig.layers) {
        if (layer.bone >= rig.bones.size() || layer.clip >= rig.clips.size()) return false;
        float w = influence(layer.weight,layer.input,inputs);
        if (!(w>=0 && w<=1)) return false;
        if (!w) continue;
        const auto& clip = rig.clips[layer.clip];
        for (const auto& track : clip.tracks) {
            if (track.bone >= rig.bones.size() || track.keys.empty()) return false;
            // Bones are stored parent first. No scratch mask or second pose.
            int joint = int(track.bone);
            while (layer.children && joint > int(layer.bone)) {
                const int parent = rig.bones[joint].parent;
                if (parent >= joint) return false;
                joint = parent;
            }
            if (joint != int(layer.bone)) continue;
            float& dst = component(pose[track.bone].local,track.channel);
            auto bind = rig.bones[track.bone].bind;
            float offset = evaluate(track.keys,phase*clip.duration) -
                           (layer.additive ? component(bind,track.channel) : dst);
            if (unsigned(track.channel)>=3 && unsigned(track.channel)<=5)
                offset -= 360*std::floor(offset/360+.5f);
            dst += w*offset;
        }
    }
    return true;
}

struct BoneMap {
    static constexpr unsigned skip=~0u; // omit even if there is an exact name match
    unsigned source{}, target{};
};

// One-way authoring conversion. Preserve key times, interpolation and derivatives.
// Local axes must agree. Length ratios adapt translation, including root motion.
inline bool retargetClip(const auto& source, unsigned index, const auto& destination,
                         auto& result, std::span<const BoneMap> remap = {}) {
    if (index>=source.clips.size()) return false;
    for (unsigned i=0;i<remap.size();++i) {
        const auto& m=remap[i];
        if (m.source>=source.bones.size() || (m.target!=BoneMap::skip && m.target>=destination.bones.size())) return false;
        for (unsigned j=0;j<i;++j) if (remap[j].source==m.source) return false;
    }
    auto& src = source.clips[index];
    result.duration = src.duration;
    result.loop = src.loop;
    result.tracks.clear();
    for (const auto& t : src.tracks) {
        if (t.bone>=source.bones.size()) return false;
        const auto& from = source.bones[t.bone];
        int match = destination.bone(from.name);
        for (const auto& m : remap)
            if (m.source==t.bone) { match=m.target==BoneMap::skip ? -1 : int(m.target); break; }
        if (match<0) continue;
        for (auto& other : result.tracks)
            if (other.bone==unsigned(match) && other.channel==t.channel) return false;
        const auto& to = destination.bones[match];
        auto a=from.bind, b=to.bind;
        float origin=component(a,t.channel), rest=component(b,t.channel);
        float factor=1;
        if (unsigned(t.channel)<3) {
            if (!(from.length>0)) return false;
            factor=to.length/from.length;
        } else if (unsigned(t.channel)>=6 && std::abs(origin)>1e-6f) factor=rest/origin;
        auto& track=result.tracks.emplace_back();
        track.bone=unsigned(match);
        track.channel=t.channel;
        for (auto key : t.keys) {
            key.value = rest+(key.value-origin)*factor;
            key.inSlope *= factor;
            key.outSlope *= factor;
            track.keys.push_back(key);
        }
    }
    return !result.tracks.empty();
}
}
