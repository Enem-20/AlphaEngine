#include "Check.hpp"
#include "../src/modules/resources/Playback.hpp"
#include <atomic>
#include <thread>

using namespace Alpha::Engine;

namespace {
std::atomic_uint attempts;
SDL_AudioDeviceID SDLCALL openDevice(SDL_AudioDeviceID id, const SDL_AudioSpec* spec) {
    if (++attempts == 1) {
        SDL_SetError("temporary test failure");
        return 0;
    }
    return SDL_OpenAudioDevice(id, spec);
}
}

int main() {
    Host host{};
    host.loadAsset = [](void*, const char*, const char*, AssetView* view, char*, std::size_t) noexcept {
        static const float samples[128]{};
        static const AudioClip clip{48000, 1, samples};
        *view = {AudioClip::assetType, sizeof(AudioClip), alignof(AudioClip), &clip, 1};
        return true;
    };
    host.headless = true;
    detail::AudioPlayback silent(host, openDevice);
    CHECK_ERROR(silent.play("sound.wav"));
    CHECK(attempts == 0);
    host.headless = false;
    detail::AudioPlayback playback(host, openDevice);
    playback.setVolume(.5f);
    CHECK_ERROR(playback.play("sound.wav"));
    CHECK(attempts == 1);
    {
        std::jthread concurrent[4];
        for (auto& worker : concurrent)
            worker = std::jthread([&] { MUST(playback.play("sound.wav")); });
    }
    CHECK(attempts == 2);
    playback.collect();
}
