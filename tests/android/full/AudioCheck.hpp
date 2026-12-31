#pragma once

#include "AudioOutput.hpp"
#include <Alpha/Engine/GameAudio.hpp>

namespace Alpha::Engine::Android {

bool pullAudio(std::int16_t* output, unsigned frames) noexcept;

// Exercise the actual GameAudio implementation through the runtime, replacing
// only the system output queue so that QEMU can inspect the stereo samples.
inline Status checkAudio(GameAudio& audio) {
    alignas(4) constexpr unsigned char adpcm[64]{0, 1, 0x31, 0xa7};
    auto sound = audio.uploadSound(adpcm, sizeof adpcm);
    if (!sound) return fail(sound.error());
    if (sound->samples != 28) return fail("ADPCM end marker ignored");
    auto voice = audio.start(*sound, 24000, 8192, 4096);
    if (!voice) return fail(voice.error());

    std::int16_t pcm[6]{};
    audioPaused(false);
    if (!pullAudio(pcm, 3) || pcm[0] != 2048 || pcm[1] != 1024 || pcm[2] != 4096 ||
        pcm[3] != 2048 || pcm[4] != 6144 || pcm[5] != 3072)
        return fail("Incorrect Android ADPCM decoding, stereo levels or interpolation");
    audioPaused(true);
    const bool advanced = pullAudio(pcm, 3);
    const bool mixed = audio.mix(*voice, 0, 8192);
    audioPaused(false);
    if (advanced || !mixed || !pullAudio(pcm, 3) || pcm[0] != 0 || pcm[1] != 10240 ||
        pcm[2] != 0 || pcm[3] != 14336 || pcm[4] != 0 || pcm[5] != 1024)
        return fail("Android audio cursor or levels changed across pause");
    audio.stop(*voice);
    if (*voice || !pullAudio(pcm, 1) || pcm[0] || pcm[1]) return fail("Android voice did not stop");
    return {};
}

}
