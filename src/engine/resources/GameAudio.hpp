#pragma once

#include <Alpha/Contracts/Result.hpp>
#include <cstdint>
#if !ALPHA_PS1
#include <memory>
#endif

namespace Alpha::Engine {

namespace detail { class DesktopHost; }

#if !ALPHA_PS1
class GameAudio;
namespace detail {
[[nodiscard]] GameAudio& desktopAudio(std::shared_ptr<GameAudio>& storage, bool silent) noexcept;
}
#endif

struct Sound {
    unsigned address{}, samples{};
    explicit operator bool() const noexcept { return address != 0; }
};
struct AudioVoice {
    unsigned ticket{};
    explicit operator bool() const noexcept { return ticket != 0; }
};

class GameAudio {
    friend class detail::DesktopHost;
    friend class GameDevice;
    static constexpr unsigned firstSample = 0x1040, storage = 0x80000, transferSize = 64;
    static constexpr unsigned voices = 24;
#if !ALPHA_PS1
    struct State;
    State* state_{};
#endif
public:
    // The runtime or a scene can be destroyed first. Intrusive observers keep
    // this allocation-free, including builds which never open a spatial scene.
    class Lease {
        friend class GameAudio;
        GameAudio* device_{};
        Lease* next_{};
    public:
        Lease() = default;
        Lease(const Lease&) = delete;
        Lease& operator=(const Lease&) = delete;
        ~Lease() { reset(); }
        void reset(GameAudio* audio = nullptr) {
            if (device_ == audio) return;
            if (device_) {
                auto** p = &device_->leases_;
                while (*p != this) p = &(*p)->next_;
                *p = next_;
            }
            device_ = audio;
            if (audio) { next_ = audio->leases_; audio->leases_ = this; }
        }
        GameAudio* get() const noexcept { return device_; }
    };
private:
    Lease* leases_{};
    unsigned starts_[storage / transferSize / 32]{};
    unsigned next_{}, voice_{};
    bool silent_{}, retired_{};
#if !ALPHA_PS1
    friend GameAudio& detail::desktopAudio(std::shared_ptr<GameAudio>&, bool) noexcept;
    bool deferred_{};
#endif

    [[nodiscard]] Status activate();
    [[nodiscard]] Status transfer(const void* adpcm, unsigned bytes, unsigned blocks);
    [[nodiscard]] Status trigger(unsigned slot, Sound sound, unsigned rate, unsigned left, unsigned right);
    void levels(unsigned slot, unsigned left, unsigned right);
    void release(unsigned slot);
    void deactivate();
    void retire() {
        close();
        retired_ = true;
    }

    enum class Activation { Immediate, OnUpload };
    [[nodiscard]] Status initialize(bool silent, Activation activation) {
        if (retired_) return fail("Runtime is shut down");
        if (next_) return fail("Audio device already open");
        if (!silent && activation == Activation::Immediate) {
            if (auto status = activate(); !status) return status;
        }
#if !ALPHA_PS1
        deferred_ = false;
#endif
        silent_ = silent;
        next_ = firstSample;
        voice_ += voices; // Invalidate all outstanding handles on reopen.
        for (auto& bits : starts_) bits = 0;
        return {};
    }

public:
    GameAudio() = default;
    GameAudio(const GameAudio&) = delete;
    GameAudio& operator=(const GameAudio&) = delete;
    ~GameAudio() { close(); }

    [[nodiscard]] Status open(bool silent = false) {
        return initialize(silent, Activation::Immediate);
    }

    [[nodiscard]] Result<Sound> uploadSound(const void* adpcm, unsigned bytes) {
#if !ALPHA_PS1
        if (deferred_) {
            if (auto status = initialize(silent_, Activation::OnUpload); !status) return fail(std::move(status).error());
        }
#endif
        if (!next_) return fail("Audio device is closed");
        if (!adpcm || (reinterpret_cast<std::uintptr_t>(adpcm) & 3) || !bytes || bytes % transferSize)
            return fail("Expected aligned SPU ADPCM data in 64-byte units");
        if (bytes > storage - next_) return fail("Audio memory exhausted");
        const auto* data = static_cast<const unsigned char*>(adpcm);
        unsigned blocks = 0;
        for (unsigned i = 0; i < bytes; i += 16) {
            if ((data[i] >> 4) > 4 || (data[i] & 15) > 12)
                return fail("Invalid SPU ADPCM predictor or shift");
            if (data[i + 1] & 1) {
                if (data[i + 1] & 2) return fail("Looping ADPCM is unsupported");
                blocks = i / 16 + 1;
                break;
            }
        }
        if (!blocks) return fail("SPU ADPCM sample lacks end marker");
        if (!silent_) {
            if (auto status = transfer(adpcm, bytes, blocks); !status) return fail(status.error());
        }
        const unsigned index = next_ / transferSize;
        starts_[index / 32] |= 1u << (index % 32);
        const Sound sound{next_, blocks * 28};
        next_ += bytes;
        return sound;
    }

    // Monotonic tickets keep a stolen slot safe without a per-voice ownership table.
    [[nodiscard]] Result<AudioVoice> start(Sound sound, unsigned rate, unsigned left, unsigned right) {
        const unsigned index = sound.address / transferSize;
        if (sound.address >= next_ || sound.address % transferSize ||
            !(starts_[index / 32] & (1u << (index % 32))))
            return fail("Invalid sound handle");
        if (rate < 11 || rate >= 4 * 44100 || left > 0x3fff || right > 0x3fff)
            return fail("Invalid sound rate or volume");
        unsigned ticket = voice_ + 1;
        if (!ticket) ticket = voices;
        if (!silent_) {
            if (auto status = trigger(ticket % voices, sound, rate, left, right); !status) return fail(status.error());
        }
        voice_ = ticket;
        return AudioVoice{ticket};
    }
    [[nodiscard]] bool owns(AudioVoice voice) const noexcept {
        return next_ && voice && voice_ - voice.ticket < voices;
    }
    bool mix(AudioVoice voice, unsigned left, unsigned right) {
        if (!owns(voice) || left > 0x3fff || right > 0x3fff) return false;
        if (!silent_) levels(voice.ticket % voices, left, right);
        return true;
    }
    void stop(AudioVoice& voice) {
        if (owns(voice) && !silent_) release(voice.ticket % voices);
        voice = {};
    }
    [[nodiscard]] Status play(Sound sound, unsigned rate, unsigned volume = 0x2000) {
        auto result = start(sound, rate, volume, volume);
        if (!result) return fail(result.error());
        return {};
    }

    void close() {
        while (leases_) leases_->reset();
        if (next_ && !silent_) deactivate();
#if !ALPHA_PS1
        deferred_ = false;
#endif
        next_ = 0;
    }
};

}
