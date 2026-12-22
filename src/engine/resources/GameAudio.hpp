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
    unsigned address{};
    explicit operator bool() const noexcept { return address != 0; }
};

class GameAudio {
    friend class detail::DesktopHost;
    friend class GameDevice;
    static constexpr unsigned firstSample = 0x1040, storage = 0x80000, transferSize = 64;
    static constexpr unsigned voices = 24;
    struct State;
    State* state_{};
    unsigned starts_[storage / transferSize / 32]{};
    unsigned next_{}, voice_{};
    bool silent_{}, retired_{};
#if !ALPHA_PS1
    friend GameAudio& detail::desktopAudio(std::shared_ptr<GameAudio>&, bool) noexcept;
    bool deferred_{};
#endif

    [[nodiscard]] Status activate();
    [[nodiscard]] Status transfer(const void* adpcm, unsigned bytes, unsigned blocks);
    [[nodiscard]] Status trigger(Sound sound, unsigned rate, unsigned volume);
    void deactivate();
    void retire() {
        close();
        retired_ = true;
    }

public:
    GameAudio() = default;
    GameAudio(const GameAudio&) = delete;
    GameAudio& operator=(const GameAudio&) = delete;
    ~GameAudio() { close(); }

    [[nodiscard]] Status open(bool silent = false) {
        if (retired_) return fail("Runtime is shut down");
        if (next_) return fail("Audio device already open");
        if (!silent) {
            if (auto status = activate(); !status) return status;
        }
#if !ALPHA_PS1
        deferred_ = false;
#endif
        silent_ = silent;
        next_ = firstSample;
        voice_ = 0;
        for (auto& bits : starts_) bits = 0;
        return {};
    }

    [[nodiscard]] Result<Sound> uploadSound(const void* adpcm, unsigned bytes) {
#if !ALPHA_PS1
        if (deferred_) {
            if (auto status = open(silent_); !status) return fail(std::move(status).error());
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
        const Sound sound{next_};
        next_ += bytes;
        return sound;
    }

    [[nodiscard]] Status play(Sound sound, unsigned rate, unsigned volume = 0x2000) {
        const unsigned index = sound.address / transferSize;
        if (sound.address >= next_ || sound.address % transferSize ||
            !(starts_[index / 32] & (1u << (index % 32))))
            return fail("Invalid sound handle");
        if (rate < 11 || rate >= 4 * 44100 || volume > 0x3fff)
            return fail("Invalid sound rate or volume");
        if (!silent_) {
            if (auto status = trigger(sound, rate, volume); !status) return status;
        }
        voice_ = (voice_ + 1) % voices;
        return {};
    }

    void close() {
        if (next_ && !silent_) deactivate();
#if !ALPHA_PS1
        deferred_ = false;
#endif
        next_ = 0;
    }
};

}
