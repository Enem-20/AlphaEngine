#pragma once
#include <Alpha/Engine/Sequence.hpp>

namespace Alpha::Engine {
enum class Cue : unsigned short {
    Scalar, CameraX, CameraY, CameraZ, CameraYaw, CameraPitch, FieldOfView,
    AnimationTime, AnimationSpeed, AnimationClip, AudioGain, AudioPitch, AudioTrigger,
    WidgetX, WidgetY, WidgetAlpha, Event
};
struct SequenceTrack {
    unsigned short track;
    Cue channel;
    unsigned target;
    constexpr bool discrete() const {
        return channel==Cue::AudioTrigger || channel==Cue::AnimationClip || channel==Cue::Event;
    }
};
struct SequenceSample {
    SequenceTrack binding;
    unsigned tick;
    int value;
    // Adapters accept the engine components and plain project values. A
    // console using its own units can consume the integer value directly.
    constexpr bool transform(auto& t) const requires requires { t.position.x; t.rotation.y; } {
        const float n=value*.01f;
        switch (binding.channel) {
        case Cue::CameraX: t.position.x=n; break;
        case Cue::CameraY: t.position.y=n; break;
        case Cue::CameraZ: t.position.z=n; break;
        case Cue::CameraYaw: t.rotation.y=n; break;
        case Cue::CameraPitch: t.rotation.x=n; break;
        default: return false;
        }
        return true;
    }
    constexpr bool camera(auto& c) const requires requires { c.verticalFov; } {
        if (binding.channel!=Cue::FieldOfView || value<1 || value>179) return false;
        c.verticalFov=float(value);
        return true;
    }
    constexpr bool animation(auto& p, const auto& rig, auto pose, float fade=0) const
        requires requires { p.play({0,false},pose,fade); rig.clips.size(); } {
        switch (binding.channel) {
        case Cue::AnimationTime: p.time=float(value)/60.f; break;
        case Cue::AnimationSpeed: p.speed=value*.01f; break;
        case Cue::AnimationClip:
            if (value<0 || unsigned(value)>=rig.clips.size()) return false;
            p.play({unsigned(value),false},pose,fade);
            break;
        default: return false;
        }
        return true;
    }
    constexpr bool audio(auto& source) const requires requires { source.playing; source.trigger; source.volume; source.pitch; } {
        switch (binding.channel) {
        case Cue::AudioGain: source.volume=value*.01f; break;
        case Cue::AudioPitch: source.pitch=value*.01f; break;
        case Cue::AudioTrigger:
            source.playing=value!=0;
            if (source.playing) ++source.trigger;
            break;
        default: return false;
        }
        return true;
    }
    constexpr bool widget(auto& rect, auto& tint) const requires requires { rect.x; rect.y; tint.color; } {
        switch (binding.channel) {
        case Cue::WidgetX: rect.x=float(value); break;
        case Cue::WidgetY: rect.y=float(value); break;
        case Cue::WidgetAlpha: tint.color=(tint.color & ~255u) | unsigned(value); break;
        default: return false;
        }
        return true;
    }
};

// Non-owning ROM view. No clock, heap or global registry. Binding targets are
// stable project slots, resolved once by the caller when entering the scene.
class Cinematic {
    const SequenceKey* keys_;
    const SequenceTrack* tracks_;
    unsigned size_, count_;
public:
    constexpr Cinematic(const SequenceKey* k,unsigned n,const SequenceTrack* t,unsigned m)
        : keys_(k),tracks_(t),size_(n),count_(m) {}
    template<unsigned N, unsigned M>
    constexpr Cinematic(const SequenceKey (&k)[N],const SequenceTrack (&t)[M]):Cinematic(k,N,t,M) {}
    static constexpr bool accepts(SequenceTrack t, int v) {
        switch(t.channel) {
        case Cue::AudioGain: return v>=0 && v<=200;
        case Cue::AudioPitch: return v>=25 && v<=400;
        case Cue::WidgetAlpha: return v>=0 && v<=255;
        case Cue::AnimationTime: case Cue::AnimationClip: return v>=0;
        case Cue::FieldOfView: return v>=1 && v<=179;
        default: return t.channel<=Cue::Event;
        }
    }
    constexpr bool valid() const {
        if (!tracks_ || !Sequence(keys_,size_).valid()) return false;
        unsigned cursor{};
        for (unsigned i=0;i<count_;++i) {
            const auto t=tracks_[i];
            if (cursor==size_ || keys_[cursor].track!=t.track) return false;
            while (cursor<size_ && keys_[cursor].track==t.track) {
                auto k=keys_[cursor++];
                if ((k.mode==2)!=t.discrete() || !accepts(t,k.value)) return false;
            }
        }
        return cursor==size_;
    }
    template<class Apply> requires requires(Apply& fn, SequenceSample s) { fn(s); }
    constexpr void seek(unsigned tick,Apply&& apply) const {
        Sequence sequence(keys_,size_);
        for (unsigned i=0;i<count_;++i) {
            auto t=tracks_[i];
            if (t.discrete()) continue;
            int n=sequence.sample(t.track,tick,32768);
            if (n!=32768) apply(SequenceSample{t,tick,n});
        }
    }
    // Visit discrete cues in temporal order even after a long skipped span.
    // Jump straight to the next occupied tick without a per-tick scan.
    template<class Apply> requires requires(Apply& fn, SequenceSample s) { fn(s); }
    constexpr void advance(unsigned first,unsigned end,Apply&& apply) const {
        if (first>=end || first>65535) return;
        if (end>65536) end=65536;
        Sequence sequence(keys_,size_);
        for (unsigned tick=first;tick<end;) {
            unsigned next=end;
            for (unsigned i=0;i<count_;++i) {
                auto t=tracks_[i];
                if (!t.discrete()) continue;
                auto k=sequence.nextKey(t.track,tick);
                if (k && k->tick==tick) {
                    apply(SequenceSample{t,k->tick,k->value});
                    if (tick+1>=end) continue;
                    k=sequence.nextKey(t.track,tick+1);
                }
                if (k && k->tick<next) next=k->tick;
            }
            tick=next;
        }
        seek(end-1,apply);
    }
};
}
