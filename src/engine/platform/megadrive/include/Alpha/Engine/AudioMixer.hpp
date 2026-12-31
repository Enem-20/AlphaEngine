#pragma once

#include <Alpha/Engine/Audio.hpp>

namespace Alpha::Engine::MegaDrive {
// Same group indices as AudioScene and the editor's AMX1 format.
enum AudioGroup : Byte { Effects, Music, Dialogue, Ambience };

struct AudioBus {
    Word gain{256}; // Q8, 256 = unity, 512 = maximum
    signed char pan{}; // -1, 0, +1
    bool mute{}, solo{};

    constexpr bool valid() const noexcept { return gain <= 512 && pan >= -1 && pan <= 1; }
};
struct AudioPoint {
    short x{}, y{}, z{};
};
struct AudioSource {
    AudioGroup group{Effects};
    Byte volume{15};
    AudioPoint position{};
    Word nearDistance{}, farDistance{}; // zero farDistance disables spatialization
    Pan pan{Pan::Center};

    constexpr bool valid() const noexcept {
        return group <= Ambience && volume <= 15 && (!farDistance || nearDistance < farDistance) &&
               (pan == Pan::Center || pan == Pan::Left || pan == Pan::Right);
    }
};
struct AudioLevels {
    Byte volume{};
    Pan pan{Pan::Center};
};

// Optional mixer with fixed storage. Only start() calls through this instance
// are tracked. Direct GameAudio voices and their existing controls stay independent.
class AudioMixer {
    struct Slot {
        AudioVoice voice;
        AudioSource source;
        AudioLevels applied;
    };
    Slot slots_[10]{};
    Word tracked_{};

    static constexpr unsigned delta(int a, int b) noexcept {
        return unsigned(a > b ? a - b : b - a);
    }

    // Max + 3/8 middle + 1/4 min. No squares, square root, or 16-bit overflow
    // even when emitter and listener sit at opposite signed coordinate limits.
    static constexpr unsigned distance(unsigned x, unsigned y, unsigned z) noexcept {
        auto order = [](unsigned& a, unsigned& b) {
            if (a < b) {
                const unsigned temp = a;
                a = b;
                b = temp;
            }
        };
        order(x, y);
        order(y, z);
        order(x, y);
        return x + ((3 * y + 2 * z + 4) >> 3);
    }

    AudioVoice track(AudioVoice voice, const AudioSource& source, AudioLevels levels) noexcept {
        if (voice) {
            const unsigned i = voice.ticket & 15;
            slots_[i] = {voice, source, levels};
            tracked_ |= 1u << i;
        }
        return voice;
    }

public:
    static constexpr unsigned groups = 4;
    static constexpr unsigned bytes = 4 + 12 * (groups + 1);
    AudioBus master, buses[groups];
    AudioPoint listener{};

    // Only commit a complete, supported preset. Reject non-neutral DSP fields.
    [[nodiscard]] bool load(const Byte* data, unsigned size) noexcept {
        if (!data || size != bytes || data[0] != 'A' || data[1] != 'M' || data[2] != 'X' || data[3] != 1)
            return false;
        AudioBus values[groups + 1];
        const Byte* p = data + 4;
        const auto read = [&]() {
            const unsigned word = p[0] | (unsigned(p[1]) << 8);
            p += 2;
            return word;
        };
        for (unsigned i = 0; i <= groups; ++i) {
            const unsigned gain = read(), pitch = read(), pan = read();
            const unsigned echo = read(), delay = read(), flags = read();
            if (gain > 2000 || pitch != 1000 || pan > 2000 || echo || delay > 1000 || flags > 3 || (!i && (flags & 2)))
                return false;
            auto& bus = values[i];
            bus.gain = Word((gain * 256 + 500) / 1000);
            bus.pan = pan <= 500 ? -1 : pan >= 1500 ? 1 : 0;
            bus.mute = flags & 1;
            bus.solo = flags & 2;
        }
        master = values[0];
        for (unsigned i = 0; i < groups; ++i) buses[i] = values[i + 1];
        return true;
    }

    [[nodiscard]] constexpr AudioLevels route(const AudioSource& source) const noexcept {
        if (!source.valid() || !master.valid() || master.mute || master.solo) return {};
        const auto& bus = buses[source.group];
        if (!bus.valid() || bus.mute) return {};
        if (!bus.solo) {
            for (const auto& other : buses) if (other.solo) return {};
        }
        unsigned gain = (unsigned(master.gain) * bus.gain + 128) >> 8;
        int pan = master.pan + bus.pan + (source.pan == Pan::Right) - (source.pan == Pan::Left);
        if (source.farDistance) {
            const auto position = source.position;
            const unsigned dx = delta(position.x, listener.x);
            const unsigned d = distance(dx, delta(position.y, listener.y), delta(position.z, listener.z));
            if (d >= source.farDistance) return {};
            if (d > source.nearDistance) {
                const unsigned attenuation = ((source.farDistance - d) << 8) /
                                             (source.farDistance - source.nearDistance);
                gain = (gain * attenuation + 128) >> 8;
            }
            if (dx && 2 * dx >= d) pan += position.x < listener.x ? -1 : 1;
        }
        const unsigned level = (gain * source.volume + 128) >> 8;
        return {Byte(level < 15 ? level : 15), pan < 0 ? Pan::Left : pan > 0 ? Pan::Right : Pan::Center};
    }

    AudioVoice start(GameAudio& audio, Sound sound, AudioSource source = {}) noexcept {
        if (source.pan == Pan::Center) source.pan = sound.pan;
        if (!source.valid()) return {};
        const auto levels = route(source);
        sound.pan = levels.pan;
        return track(audio.start(sound, levels.volume), source, levels);
    }

    AudioVoice start(GameAudio& audio, Sample sample, const AudioSource& source = {}) noexcept {
        if (!source.valid()) return {};
        const auto levels = route(source);
        return track(audio.sampleVoice(sample, sample.rate_, levels.pan, levels.volume), source, levels);
    }

    bool set(AudioVoice voice, const AudioSource& source) noexcept {
        const unsigned i = voice.ticket & 15;
        if (i >= 10 || !(tracked_ & (1u << i)) || slots_[i].voice.ticket != voice.ticket || !source.valid())
            return false;
        slots_[i].source = source;
        return true;
    }

    // No register traffic for unchanged levels. The runtime advances voice
    // lifetimes separately, once per frame, even if no mixer is present.
    void update(GameAudio& audio) noexcept {
        for (unsigned i = 0, mask = tracked_; mask; ++i, mask >>= 1) {
            if (!(mask & 1)) continue;
            auto& slot = slots_[i];
            if (!audio.owns(slot.voice)) {
                tracked_ &= ~(1u << i);
                continue;
            }
            const auto levels = route(slot.source);
            if (slot.applied.volume != levels.volume) audio.level(slot.voice, levels.volume);
            if (i >= 4 && slot.applied.pan != levels.pan) audio.pan(slot.voice, levels.pan);
            slot.applied = levels;
        }
    }
};
}
