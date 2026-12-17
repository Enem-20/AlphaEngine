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

    SDL_AudioDeviceID device{};
    SDL_AudioStream* streams[voices]{};
    Clip clips[storage / transferSize];
};

Status GameAudio::activate() {
    auto state = std::unique_ptr<State>(new (std::nothrow) State);
    if (!state) return fail("Audio allocation failed");
    if (!SDL_InitSubSystem(SDL_INIT_AUDIO)) return fail(SDL_GetError());
    state->device = SDL_OpenAudioDevice(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, nullptr);
    if (!state->device) {
        auto error = fail(SDL_GetError());
        SDL_QuitSubSystem(SDL_INIT_AUDIO);
        return error;
    }
    state_ = state.release();
    return {};
}

Status GameAudio::transfer(const void* adpcm, unsigned, unsigned blocks) {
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

Status GameAudio::trigger(Sound sound, unsigned rate, unsigned volume) {
    const SDL_AudioSpec format{SDL_AUDIO_S16, 1, static_cast<int>(rate)};
    auto& stream = state_->streams[voice_];
    if (!stream) {
        stream = SDL_CreateAudioStream(&format, &format);
        if (!stream) return fail(SDL_GetError());
        if (!SDL_BindAudioStream(state_->device, stream)) {
            auto error = fail(SDL_GetError());
            SDL_DestroyAudioStream(stream);
            stream = nullptr;
            return error;
        }
    } else if (!SDL_ClearAudioStream(stream) || !SDL_SetAudioStreamFormat(stream, &format, nullptr)) {
        return fail(SDL_GetError());
    }
    const auto& clip = state_->clips[sound.address / transferSize];
    if (!SDL_SetAudioStreamGain(stream, static_cast<float>(volume) / 0x4000) ||
        !SDL_PutAudioStreamData(stream, clip.pcm.get(), clip.bytes) ||
        !SDL_FlushAudioStream(stream)) return fail(SDL_GetError());
    return {};
}

void GameAudio::deactivate() {
    for (auto* stream : state_->streams) if (stream) SDL_DestroyAudioStream(stream);
    SDL_CloseAudioDevice(state_->device);
    SDL_QuitSubSystem(SDL_INIT_AUDIO);
    delete state_;
    state_ = nullptr;
}
}
