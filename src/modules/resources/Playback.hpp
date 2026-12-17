#pragma once

#include <Alpha/Engine/Module.hpp>
#include <SDL3/SDL_audio.h>
#include <SDL3/SDL_init.h>
#include <SDL3/SDL_version.h>
#include <climits>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace Alpha::Engine::detail {

class AudioPlayback {
    struct Release {
        Asset<AudioClip> clip;
        void operator()(SDL_AudioStream* stream) const noexcept { SDL_DestroyAudioStream(stream); }
    };
    using Voice = std::unique_ptr<SDL_AudioStream, Release>;
    struct alignas(64) Track { std::vector<Voice> voices; };

    AssetReader assets_;
    JobService jobs_;
    void* context_;
    decltype(Host::reportError) reportError_;
    std::vector<Track> tracks_;
    bool initialized_{};
    std::once_flag open_;
    SDL_AudioDeviceID device_{};
    float volume_ = 1.f;
    std::string error_;

public:
    explicit AudioPlayback(const Host& host)
        : assets_(host.resources()), jobs_(host.jobs), context_(host.context),
          reportError_(host.reportError), tracks_(jobs_.workerCount + 1) {
        if (host.headless) {
            error_ = "Playback disabled in headless mode";
        } else {
            initialized_ = SDL_InitSubSystem(SDL_INIT_AUDIO);
            if (!initialized_) error_ = SDL_GetError();
        }
    }

    ~AudioPlayback() {
        tracks_.clear();
        if (device_) SDL_CloseAudioDevice(device_);
        if (initialized_) SDL_QuitSubSystem(SDL_INIT_AUDIO);
    }

    void setVolume(float volume) noexcept {
        volume_ = volume;
        if (device_ && !SDL_SetAudioDeviceGain(device_, volume_))
            reportError_(context_, SDL_GetError());
    }

    Status play(const std::string& path) {
        if (!initialized_) return fail(error_);
        auto asset = assets_.load<AudioClip>(path);
        if (!asset) return std::unexpected(std::move(asset).error());
        const auto& clip = **asset;
        if (clip.samples.empty() || !clip.channels || clip.samples.size() % clip.channels || !clip.sampleRate)
            return fail("Invalid audio clip");
        if (clip.sampleRate > INT_MAX || clip.channels > INT_MAX || clip.samples.size_bytes() > INT_MAX)
            return fail("Audio clip exceeds SDL format limits");

        std::call_once(open_, [this] {
            device_ = SDL_OpenAudioDevice(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, nullptr);
            if (!device_) {
                error_ = SDL_GetError();
            } else if (volume_ != 1.f && !SDL_SetAudioDeviceGain(device_, volume_)) {
                error_ = SDL_GetError();
                SDL_CloseAudioDevice(device_);
                device_ = 0;
            }
        });
        if (!device_) return fail(error_);

        const SDL_AudioSpec spec{SDL_AUDIO_F32, int(clip.channels), int(clip.sampleRate)};
        Voice voice(SDL_CreateAudioStream(&spec, &spec), Release{std::move(*asset)});
        if (!voice) return fail(SDL_GetError());
        const auto bytes = static_cast<int>(clip.samples.size_bytes());
#if SDL_VERSION_ATLEAST(3, 4, 0)
        if (!SDL_PutAudioStreamDataNoCopy(voice.get(), clip.samples.data(), bytes, nullptr, nullptr))
#else
        if (!SDL_PutAudioStreamData(voice.get(), clip.samples.data(), bytes))
#endif
            return fail(SDL_GetError());
        if (!SDL_FlushAudioStream(voice.get()) || !SDL_BindAudioStream(device_, voice.get()))
            return fail(SDL_GetError());

        tracks_[jobs_.workerIndex()].voices.push_back(std::move(voice));
        return {};
    }

    void collect() {
        if (!device_) return;
        for (auto& track : tracks_)
            std::erase_if(track.voices, [](const Voice& voice) {
                return SDL_GetAudioStreamAvailable(voice.get()) <= 0;
            });
    }
};

}
