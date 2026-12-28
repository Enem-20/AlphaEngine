#pragma once

#include <Alpha/Contracts/Transform.hpp>
#include <Alpha/Engine/GameAudio.hpp>
#include <Alpha/Engine/AudioScene.hpp>
#include <algorithm>
#include <cmath>

namespace Alpha::Engine {
struct AudioBus {
    float gain{1}, pitch{1}, pan{}, echo{}, delay{.12f};
    bool mute{}, solo{};
    bool valid() const noexcept {
        return gain >= 0 && gain <= 2 && pitch >= .5f && pitch <= 2 && pan >= -1 && pan <= 1 && echo >= 0 &&
               echo <= 1 && delay >= 0 && delay <= 1;
    }
};

// One fixed-size asset, no runtime JSON, dynamic dispatch or heap state.
struct AudioMixer {
    static constexpr unsigned groups = AudioGroups::count;
    AudioBus master, buses[groups];
    static constexpr unsigned bytes = 4 + 12 * (groups + 1);
    struct Binary {
        unsigned char data[bytes]{};
    };

    bool valid() const noexcept {
        if (!master.valid() || master.solo) return false;
        for (const auto& b : buses)
            if (!b.valid()) return false;
        return true;
    }
    AudioBus route(unsigned group) const {
        if (group >= groups) return {.gain = 0, .mute = true};
        AudioBus b = buses[group];
        bool solo = false;
        for (const auto& other : buses)
            solo |= other.solo;
        b.mute = master.mute || b.mute || (solo && !b.solo);
        b.gain = b.mute ? 0 : b.gain * master.gain;
        b.pan += master.pan;
        b.pitch *= master.pitch;
        if (master.echo > b.echo) {
            b.echo = master.echo;
            b.delay = master.delay;
        }
        return b;
    }
    [[nodiscard]] Result<Binary> encode() const {
        if (!valid()) return fail("Invalid audio mixer bus");
        Binary out{{'A', 'M', 'X', 1}};
        auto* p = out.data + 4;
        auto write = [&](unsigned value) {
            *p++ = value & 255;
            *p++ = value >> 8;
        };
        for (unsigned i = 0; i <= groups; ++i) {
            const auto& b = i ? buses[i - 1] : master;
            for (float value : {b.gain, b.pitch, b.pan + 1, b.echo, b.delay})
                write(unsigned(value * 1000 + .5f));
            write(unsigned(b.mute) | (unsigned(b.solo) << 1));
        }
        return out;
    }
    static Result<AudioMixer> decode(const unsigned char* data, unsigned size) {
        if (!data || size != bytes || data[0] != 'A' || data[1] != 'M' || data[2] != 'X' || data[3] != 1)
            return fail("Invalid mixer file");
        AudioMixer result;
        auto* p = data + 4;
        auto read = [&]() {
            unsigned v = p[0] | unsigned(p[1]) << 8;
            p += 2;
            return v;
        };
        for (unsigned i = 0; i <= groups; ++i) {
            auto& b = i ? result.buses[i - 1] : result.master;
            b.gain = read() * .001f;
            b.pitch = read() * .001f;
            b.pan = read() * .001f - 1;
            b.echo = read() * .001f;
            b.delay = read() * .001f;
            const unsigned flags = read();
            if (flags > 3) return fail("Invalid audio bus flags");
            b.mute = flags & 1;
            b.solo = flags & 2;
        }
        if (!result.valid()) return fail("Invalid audio mixer bus");
        return result;
    }
};

namespace acoustics {
inline Vec3 delta(Vec3 a, Vec3 b) {
    return {a.x - b.x, a.y - b.y, a.z - b.z};
}
inline float dot(Vec3 a, Vec3 b) {
    return a.x * b.x + a.y * b.y + a.z * b.z;
}
inline float length(Vec3 v) {
    return std::sqrt(dot(v, v));
}
inline float unit(float value) {
    return value > 0 ? std::min(1.f, value) : 0;
}

struct Basis {
    Vec3 axis[3]{{1, 0, 0}, {0, 1, 0}, {0, 0, 1}};
    explicit Basis(Vec3 r) {
        if (!r.x && !r.y && !r.z) return;
        constexpr float rad = 3.14159265f / 180;
        float c = std::cos(r.z * rad), s = std::sin(r.z * rad);
        float y = std::cos(r.y * rad), t = std::sin(r.y * rad);
        float x = std::cos(r.x * rad), u = std::sin(r.x * rad);
        axis[0] = {c * y, s * y, -t};
        axis[1] = {c * t * u - s * x, s * t * u + c * x, y * u};
        axis[2] = {c * t * x + s * u, s * t * x - c * u, y * x};
    }
};
struct Listener {
    Vec3 position{}, right{1, 0, 0};
    float gain{1};
};
struct Wall {
    Vec3 center;
    Basis basis;
    float half[3], transmission, reflection;
    Wall() : Wall(AudioWall{}, Transform{}) {}
    Wall(const AudioWall& wall, const Transform& pose)
        : center(pose.position), basis(pose.rotation),
          half{std::abs(wall.width * pose.scale.x) * .5f, std::abs(wall.height * pose.scale.y) * .5f,
               std::abs(wall.depth * pose.scale.z) * .5f},
          transmission(unit(wall.transmission)), reflection(unit(wall.reflection)) {}
};
struct Levels {
    unsigned left{}, right{};
    static Levels stereo(float gain, float pan) {
        auto level = [=](float side) { return unsigned(unit(gain * std::sqrt(unit(.5f + .5f * side))) * 16383 + .5f); };
        return {level(-pan), level(pan)};
    }
    bool audible() const { return left || right; }
    bool operator==(const Levels&) const = default;
};
struct Mix {
    Levels dry, wet;
    unsigned rate{};
    float delay{};
};

// Accumulate line-of-sight losses and only the strongest finite surface bounce.
// A virtual source mirrored across each face gives both the path length and incoming pan.
class Path {
    Listener listener_;
    Vec3 source_;
    float near_, far_, blend_, gain_, pan_, distance_;
    float transmission_{1}, reflected_{}, reflectedPan_{}, extra_{};
    float rolloff(float distance) const {
        if (distance <= near_) return 1;
        if (distance >= far_) return 0;
        float x = (distance - near_) / (far_ - near_);
        return (1 - x * x) * near_ / distance;
    }
    float pan(Vec3 direction, float range) const {
        return range > .0001f ? dot(listener_.right, direction) / range : 0;
    }

  public:
    Path(Listener listener, Vec3 position, const AudioSource& src)
        : listener_(listener), source_(position), near_(std::max(.01f, src.nearDistance)),
          far_(std::max(near_ + .01f, src.farDistance)), blend_(unit(src.spatialBlend)),
          gain_(src.volume * listener.gain) {
        auto ray = delta(position, listener.position);
        distance_ = length(ray);
        pan_ = pan(ray, distance_) * blend_;
    }
    void wall(const Wall& wall) {
        if (blend_ == 0 || distance_ >= far_) return;
        float enter = 0, leave = 1, from[3], to[3];
        const auto origin = delta(listener_.position, wall.center), source = delta(source_, wall.center);
        for (unsigned i = 0; i < 3; ++i) {
            from[i] = dot(origin, wall.basis.axis[i]);
            to[i] = dot(source, wall.basis.axis[i]);
            const float span = to[i] - from[i], h = wall.half[i];
            if (std::abs(span) < .00001f) {
                if (std::abs(from[i]) > h) leave = -1;
            } else {
                const float a = (-h - from[i]) / span, b = (h - from[i]) / span;
                enter = std::max(enter, std::min(a, b));
                leave = std::min(leave, std::max(a, b));
            }
        }
        if (enter < leave) {
            transmission_ *= wall.transmission;
            return;
        }
        if (wall.reflection <= 0) return;
        for (unsigned i = 0; i < 3; ++i) {
            float face = from[i] < 0 ? -wall.half[i] : wall.half[i];
            if ((from[i] - face) * (to[i] - face) <= 0 || std::abs(from[i]) <= wall.half[i]) continue;
            float mirror = 2 * (to[i] - face);
            float t = (face - from[i]) / (to[i] - mirror - from[i]);
            bool hit = true;
            for (unsigned j = 0; j < 3; ++j)
                if (j != i && std::abs(from[j] + t * (to[j] - from[j])) > wall.half[j]) hit = false;
            if (!hit) continue;
            auto n = wall.basis.axis[i];
            auto ray = delta(delta(source_, listener_.position), {n.x * mirror, n.y * mirror, n.z * mirror});
            float range = length(ray), gain = rolloff(range) * wall.reflection * blend_;
            if (gain > reflected_) {
                reflected_ = gain;
                reflectedPan_ = pan(ray, range);
                extra_ = std::max(0.f, range - distance_) / 343.f;
            }
        }
    }
    Mix mix(const AudioBus& bus, unsigned rate, float pitch) const {
        const float dry = 1 - blend_ + blend_ * rolloff(distance_) * transmission_;
        const bool room = reflected_ > bus.echo * dry;
        const float gain = bus.mute ? 0 : gain_ * bus.gain;
        const auto hz = std::max(11.f, std::min(176399.f, float(rate) * pitch * bus.pitch));
        return {Levels::stereo(gain * dry, pan_ + bus.pan),
                Levels::stereo(gain * (room ? reflected_ : bus.echo * dry), (room ? reflectedPan_ : -pan_) + bus.pan),
                unsigned(hz), room ? extra_ : bus.delay};
    }
};

// A direct voice plus at most one delayed, mirrored voice. Delay scheduling is
// frame-driven so the SPU never needs separate sample memory for reflections.
class Playback {
    AudioVoice direct_, bounce_;
    Levels dry_{}, wet_{};
    float remaining_{}, wait_{-1};
    unsigned rate_{};

  public:
    void stop(GameAudio& audio) {
        audio.stop(direct_);
        audio.stop(bounce_);
        *this = {};
    }
    [[nodiscard]] Status tick(GameAudio& audio, Sound sound, const Mix& m, float dt, bool repeat) {
        remaining_ -= dt;
        if (!rate_ || (repeat && remaining_ <= 0)) {
            audio.stop(direct_);
            rate_ = m.rate;
            remaining_ = float(sound.samples) / rate_;
            dry_ = m.dry;
            if (dry_.audible() || repeat) {
                auto voice = audio.start(sound, rate_, dry_.left, dry_.right);
                if (!voice) return fail(voice.error());
                direct_ = *voice;
            }
            if (m.wet.audible() && wait_ < 0) wait_ = m.delay + dt;
        } else if (direct_ && dry_ != m.dry) {
            dry_ = m.dry;
            audio.mix(direct_, dry_.left, dry_.right);
        }
        if (wait_ >= 0 && (wait_ -= dt) <= 0) {
            wait_ = -1;
            if (m.wet.audible()) {
                audio.stop(bounce_);
                auto reflected = audio.start(sound, rate_, m.wet.left, m.wet.right);
                if (!reflected) return fail(reflected.error());
                bounce_ = *reflected;
                wet_ = m.wet;
            }
        } else if (bounce_ && wet_ != m.wet) {
            wet_ = m.wet;
            audio.mix(bounce_, wet_.left, wet_.right);
        }
        return {};
    }
};
} // namespace acoustics
} // namespace Alpha::Engine
