#pragma once

#include <Alpha/Engine/MegaDrive.hpp>

namespace Alpha::Engine::MegaDrive {
enum class Noise : Byte { PeriodicHigh, PeriodicMedium, PeriodicLow, WhiteHigh = 4, WhiteMedium, WhiteLow };
enum class Pan : Byte { Left = 0x80, Center = 0xc0, Right = 0x40 };

// Duration in update ticks. Zero sustains until stopped or stolen.
struct Sound {
    enum class Source : Byte { Tone, Noise, FM };
    Source source{};
    Word from{}, to{}, ticks{};
    Byte ratio{}, brightness{};
    Pan pan{Pan::Center};

    static constexpr Sound tone(Word hz, Word endHz, Word ticks) noexcept {
        return {Source::Tone, hz, endHz, ticks};
    }
    static constexpr Sound noise(Noise type, Word ticks) noexcept {
        return {Source::Noise, Word(type), 0, ticks};
    }
    static constexpr Sound fm(Word hz, Word ticks, Byte ratio = 2, Byte brightness = 6, Pan pan = Pan::Center) noexcept {
        return {Source::FM, hz, 0, ticks, ratio, brightness, pan};
    }
};

class Sample {
    friend class AudioMixer;
    friend class GameAudio;
    unsigned bank_{};
    Word address_{}, bytes_{}, rate_{};
    Byte shift_{};
public:
    explicit operator bool() const noexcept { return bank_ != 0; }
};

struct AudioVoice {
    unsigned ticket{};
    explicit operator bool() const noexcept { return ticket != 0; }
};

class GameAudio {
    friend class AudioMixer;
    static constexpr unsigned noise = 3, fm = 4, dac = 9;
    struct Channel {
        unsigned ticket;
        Word ticks;
    };
    struct Sweep {
        int period, step; // PSG divider in Q16
    };
    Channel channels_[10]{};
    Sweep tones_[3]{};
    unsigned bank_{};
    Word timed_{}, active_{}, next_{};
    bool silent_{}, pal_{}, pcm_{};

    AudioVoice claim(unsigned first, unsigned last, Word ticks) noexcept;
    void release(unsigned slot) noexcept;
    AudioVoice sampleVoice(Sample sample, unsigned rate, Pan direction, Byte volume) noexcept;
    void level(AudioVoice voice, Byte volume) noexcept;
public:
    static constexpr unsigned sampleCapacity = 8192 - 128;

    GameAudio() = default;
    GameAudio(const GameAudio&) = delete;
    GameAudio& operator=(const GameAudio&) = delete;
    ~GameAudio() { close(); }

    [[nodiscard]] bool open(bool silent = false) noexcept;
    void close() noexcept;
    void update() noexcept;
    [[nodiscard]] AudioVoice start(Sound sound, Byte volume = 15) noexcept;
    bool play(Sound sound, Byte volume = 15) noexcept { return bool(start(sound, volume)); }

    // Copy unsigned mono PCM into Z80 RAM before playing. DAC shares the sixth FM channel.
    [[nodiscard]] Sample uploadPcm(const Byte* pcm, unsigned bytes, Byte volume = 15) noexcept;
    // Import an editor .adpcm clip. Both sourceRate and start's rate refer to the unconverted clip.
    [[nodiscard]] Sample uploadSound(const void* adpcm, unsigned bytes, unsigned sourceRate = 22050,
                                     Byte volume = 15) noexcept;
    [[nodiscard]] AudioVoice start(Sample sample) noexcept { return start(sample, sample.rate_); }
    [[nodiscard]] AudioVoice start(Sample sample, unsigned rate, Pan pan = Pan::Center) noexcept;
    bool play(Sample sample) noexcept { return bool(start(sample)); }
    bool play(Sample sample, unsigned rate, Pan pan = Pan::Center) noexcept {
        return bool(start(sample, rate, pan));
    }

    [[nodiscard]] bool owns(AudioVoice voice) const noexcept;
    bool mix(AudioVoice voice, Byte volume) noexcept; // PSG and FM
    bool pan(AudioVoice voice, Pan direction) noexcept; // FM and DAC
    void stop(AudioVoice& voice) noexcept;
    void stopAll() noexcept;
};
}
