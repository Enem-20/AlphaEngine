#pragma once

#include <Alpha/Engine/Module.hpp>
#include <SDL3/SDL_audio.h>
#include <SDL3/SDL_init.h>
#include <SDL3/SDL_version.h>
#include <climits>
#include <chrono>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace Alpha::Engine::detail {

class PlaybackDevice {
public:
    using Open = decltype(&SDL_OpenAudioDevice);
    explicit PlaybackDevice(Open open = SDL_OpenAudioDevice) : open_(open) {}
    ~PlaybackDevice() {
        if (id_) SDL_CloseAudioDevice(id_);
        if (initialized_) SDL_QuitSubSystem(SDL_INIT_AUDIO);
    }

    Status setVolume(float value) {
        std::lock_guard lock(mutex_);
        volume_ = value;
        if (id_ && !SDL_SetAudioDeviceGain(id_, volume_)) return fail(SDL_GetError());
        return {};
    }

    Result<SDL_AudioDeviceID> acquire() {
        std::lock_guard lock(mutex_);
        if (id_) return id_;
        if (Clock::now() < retry_) return fail(error_);
        if (!initialized_) initialized_ = SDL_InitSubSystem(SDL_INIT_AUDIO);
        auto id = initialized_ ? open_(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, nullptr) : 0;
        if (!id || (volume_ != 1.f && !SDL_SetAudioDeviceGain(id, volume_))) {
            // Permit one immediate retry, then bound retries on a busy mixer.
            if (!error_.empty()) retry_ = Clock::now() + std::chrono::milliseconds(250);
            error_ = SDL_GetError();
            if (id) SDL_CloseAudioDevice(id);
            return fail(error_);
        }
        id_ = id;
        return id_;
    }

private:
    using Clock = std::chrono::steady_clock;
    std::mutex mutex_;
    Open open_;
    bool initialized_{};
    SDL_AudioDeviceID id_{};
    float volume_ = 1.f;
    Clock::time_point retry_{};
    std::string error_;
};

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
    const bool headless_;
    PlaybackDevice device_;
    std::mutex voices_;
    std::vector<Track> tracks_;

public:
    explicit AudioPlayback(const Host& host, PlaybackDevice::Open open = SDL_OpenAudioDevice)
        : assets_(host.resources()), jobs_(host.jobs), context_(host.context),
          reportError_(host.reportError), headless_(host.headless), device_(open), tracks_(jobs_.workerCount + 1) {}

    void setVolume(float volume) noexcept {
        if (auto status = device_.setVolume(volume); !status && reportError_)
            reportError_(context_, status.error().c_str());
    }

    Status play(const std::string& path) {
        if (headless_) return fail("Playback disabled in headless mode");
        auto asset = assets_.load<AudioClip>(path);
        if (!asset) return std::unexpected(std::move(asset).error());
        const auto& clip = **asset;
        if (clip.samples.empty() || !clip.channels || clip.samples.size() % clip.channels || !clip.sampleRate)
            return fail("Invalid audio clip");
        if (clip.sampleRate > INT_MAX || clip.channels > INT_MAX || clip.samples.size_bytes() > INT_MAX)
            return fail("Audio clip exceeds SDL format limits");

        auto device = device_.acquire();
        if (!device) return fail(device.error());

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
        if (!SDL_FlushAudioStream(voice.get()) || !SDL_BindAudioStream(*device, voice.get()))
            return fail(SDL_GetError());

        std::lock_guard lock(voices_);
        tracks_[jobs_.workerIndex()].voices.push_back(std::move(voice));
        return {};
    }

    void collect() {
        std::lock_guard lock(voices_);
        for (auto& track : tracks_)
            std::erase_if(track.voices, [](const Voice& voice) {
                return SDL_GetAudioStreamAvailable(voice.get()) <= 0;
            });
    }
};

}
