#include <Alpha/Engine/GameAudio.hpp>
#include <SDL3/SDL_audio.h>
#include <SDL3/SDL_init.h>
#include <algorithm>
#include <memory>
#include <new>

namespace Alpha::Engine {

GameAudio& detail::desktopAudio(std::shared_ptr<GameAudio>& storage, bool silent) noexcept {
    if (!storage) {
        storage = std::make_shared<GameAudio>();
        storage->silent_ = silent;
        storage->deferred_ = true;
    }
    return *storage;
}

struct GameAudio::State {
    struct Clip {
        std::unique_ptr<std::int16_t[]> pcm;
        int bytes{};
    };

    struct Voice {
        const std::int16_t* pcm{};
        unsigned length{}, left{}, right{}, step{};
        std::uint64_t position{};
    } active[voices]{};
    SDL_AudioStream* stream{};
    Clip clips[storage / transferSize];

    // SDL holds the stream lock during this callback. Accumulate in 32 bits and
    // clip once after mixing, so voice order cannot change the output.
    static void SDLCALL render(void* data, SDL_AudioStream* stream, int bytes, int) {
        auto& state = *static_cast<State*>(data);
        while (bytes > 0) {
            constexpr unsigned capacity = 256;
            const unsigned count = std::min(capacity, (unsigned(bytes) + 3) / 4);
            int sums[capacity * 2]{};
            for (auto& v : state.active) {
                if (!v.pcm) continue;
                for (unsigned i = 0; i < count; ++i) {
                    const auto index = unsigned(v.position >> 16);
                    if (index >= v.length) { v.pcm = nullptr; break; }
                    const auto f = int(v.position & 0xffff);
                    const auto a = int(v.pcm[index]), b = int(v.pcm[std::min(index + 1, v.length - 1)]);
                    const int sample = a + int((std::int64_t(b - a) * f) >> 16);
                    sums[2*i] += (sample * int(v.left)) >> 14;
                    sums[2*i+1] += (sample * int(v.right)) >> 14;
                    v.position += v.step;
                }
            }
            std::int16_t output[capacity * 2];
            for (unsigned i = 0; i < count * 2; ++i)
                output[i] = std::int16_t(std::clamp(sums[i], -32768, 32767));
            if (!SDL_PutAudioStreamData(stream, output, int(count * 4))) break;
            bytes -= int(count * 4);
        }
    }
};

Status GameAudio::activate() {
    auto state = std::unique_ptr<State>(new (std::nothrow) State);
    if (!state) return fail("Audio allocation failed");
    if (!SDL_InitSubSystem(SDL_INIT_AUDIO)) return fail(SDL_GetError());
    const SDL_AudioSpec format{SDL_AUDIO_S16, 2, 44100};
    state->stream = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &format, State::render, state.get());
    if (!state->stream || !SDL_ResumeAudioStreamDevice(state->stream)) {
        auto error = fail(SDL_GetError());
        if (state->stream) SDL_DestroyAudioStream(state->stream);
        SDL_QuitSubSystem(SDL_INIT_AUDIO);
        return error;
    }
    state_ = state.release();
    return {};
}

Status GameAudio::transfer(const void* adpcm, unsigned, unsigned blocks) {
    // The runtime reserves the sound bank at startup. Only a validated
    // upload needs a mixer and a physical playback device.
    if (!state_) {
        if (auto status = activate(); !status) return status;
    }
    const auto* data = static_cast<const unsigned char*>(adpcm);
    constexpr int coefficients[][2]{{0, 0}, {60, 0}, {115, -52}, {98, -55}, {122, -60}};
    const unsigned count = blocks * 28;
    std::unique_ptr<std::int16_t[]> pcm(new (std::nothrow) std::int16_t[count]);
    if (!pcm) return fail("PCM allocation failed");
    int previous = 0, older = 0;
    for (unsigned block = 0; block < blocks; ++block, data += 16) {
        const auto& filter = coefficients[data[0] >> 4];
        const int scale = 4096 >> (data[0] & 15);
        for (unsigned n = 0; n < 28; ++n) {
            const int code = (data[2 + n / 2] >> (4 * (n & 1))) & 15;
            const int residual = (code < 8 ? code : code - 16) * scale;
            const int predictor = (previous * filter[0] + older * filter[1] + 32) >> 6;
            older = previous;
            previous = std::clamp(residual + predictor, -32768, 32767);
            pcm[block * 28 + n] = static_cast<std::int16_t>(previous);
        }
    }
    state_->clips[next_ / transferSize] = {std::move(pcm), static_cast<int>(count * sizeof(std::int16_t))};
    return {};
}

Status GameAudio::trigger(unsigned slot, Sound sound, unsigned rate, unsigned left, unsigned right) {
    const auto& clip = state_->clips[sound.address / transferSize];
    if (!SDL_LockAudioStream(state_->stream)) return fail(SDL_GetError());
    state_->active[slot] = {clip.pcm.get(), unsigned(clip.bytes / sizeof(std::int16_t)), left, right,
                            unsigned(((std::uint64_t(rate) << 16) + 22050) / 44100)};
    SDL_UnlockAudioStream(state_->stream);
    return {};
}
void GameAudio::levels(unsigned slot, unsigned left, unsigned right) {
    if (!SDL_LockAudioStream(state_->stream)) return;
    state_->active[slot].left = left;
    state_->active[slot].right = right;
    SDL_UnlockAudioStream(state_->stream);
}
void GameAudio::release(unsigned slot) {
    if (!SDL_LockAudioStream(state_->stream)) return;
    state_->active[slot] = {};
    SDL_UnlockAudioStream(state_->stream);
}

void GameAudio::deactivate() {
    if (!state_) return;
    SDL_DestroyAudioStream(state_->stream);
    SDL_QuitSubSystem(SDL_INIT_AUDIO);
    delete state_;
    state_ = nullptr;
}
}
