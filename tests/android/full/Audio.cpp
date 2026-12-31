#include "AudioCheck.hpp"
#include <atomic>
#include <cstdio>
#include <thread>

namespace {
using namespace Alpha::Engine;
using namespace Alpha::Engine::Android;

Status checkConcurrentUpdates(GameAudio& audio) {
    alignas(4) constexpr unsigned char sample[64]{0, 1, 0x11};
    auto clip = audio.uploadSound(sample, sizeof sample);
    if (!clip) return fail(clip.error());
    std::atomic<bool> done{};
    bool matched = true;
    std::thread consumer([&] {
        std::int16_t pcm[AudioOutput::frames * 2];
        unsigned passes = 0;
        while (!done.load() || passes < 100) {
            if (!pullAudio(pcm, AudioOutput::frames)) { matched = false; break; }
            for (unsigned i = 0; i < AudioOutput::frames; ++i)
                if (pcm[2*i] != pcm[2*i+1]) { matched = false; return; }
            ++passes;
        }
    });
    auto produce = [&]() -> Status {
        constexpr unsigned rates[]{11, 48000, 176399};
        for (unsigned i = 0; i < 12000; ++i) {
            if (i % 100 == 0) {
                clip = audio.uploadSound(sample, sizeof sample);
                if (!clip) return fail(clip.error());
            }
            auto voice = audio.start(*clip, rates[i % 3], 8192, 8192);
            if (!voice || !audio.mix(*voice, i, i)) return fail("Concurrent voice update failed");
            if (i & 1) audio.stop(*voice);
        }
        return {};
    };
    auto status = produce();
    done.store(true);
    consumer.join();
    if (!matched) return fail("Audio callback received a torn stereo update");
    return status;
}

Status checkVoices(GameAudio& audio) {
    alignas(4) constexpr unsigned char adpcm[64]{0x10, 1, 0x01};
    auto sound = audio.uploadSound(adpcm, sizeof adpcm);
    if (!sound) return fail(sound.error());
    auto old = audio.start(*sound, 48000, 8192, 0);
    if (!old) return fail(old.error());
    std::int16_t pcm[1024];
    if (!pullAudio(pcm, 3) || pcm[0] != 2048 || pcm[2] != 1920 || pcm[4] != 1800)
        return fail("SPU predictor history failed");
    for (unsigned i = 0; i < 24; ++i) {
        auto voice = audio.start(*sound, 48000, 0, 8192);
        if (!voice || !audio.mix(*voice, 8192, 1024)) return fail("Voice allocation failed");
    }
    if (audio.owns(*old) || audio.mix(*old, 0, 0)) return fail("Stolen voice still accessible");
    audio.stop(*old);
    if (!pullAudio(pcm, 512) || pcm[0] != 32767 || pcm[1] != 6144 || pcm[3] != 5760)
        return fail("Simultaneous playback, slot replacement or clipping failed");
    for (unsigned i = 56; i < 1024; ++i)
        if (pcm[i]) return fail("Voice played beyond its last sample");

    alignas(4) unsigned char negative[64]{0, 1, 0x88};
    negative[15] = 0x80;
    auto second = audio.uploadSound(negative, sizeof negative);
    if (!second) return fail(second.error());
    second->samples = ~0u; // Metadata supplied by the caller cannot extend the PCM buffer.
    for (unsigned i = 0; i < 3; ++i)
        if (auto status = audio.play(*second, 24000); !status) return status;
    if (!pullAudio(pcm, 57) || pcm[0] != -32768 || pcm[111] != -32768 || pcm[112] || pcm[113])
        return fail("Negative saturation or last sample interpolation failed");
    return {};
}

Status checkDevice() {
    std::int16_t output[2];
    std::shared_ptr<GameAudio> storage;
    auto& audio = detail::desktopAudio(storage, false);
    alignas(4) unsigned char sample[64]{};
    if (audio.uploadSound(sample, sizeof sample) || pullAudio(output, 1))
        return fail("Invalid upload activated audio output");
    if (auto status = checkAudio(audio); !status) return status;
    if (auto status = checkVoices(audio); !status) return status;
    if (auto status = checkConcurrentUpdates(audio); !status) return status;
    audio.close();
    if (pullAudio(output, 1)) return fail("Output survived device shutdown");
    if (auto status = audio.open(true); !status) return status;
    sample[1] = 1;
    auto silent = audio.uploadSound(sample, sizeof sample);
    if (!silent || !audio.play(*silent, 44100) || pullAudio(output, 1))
        return fail("Silent mode touched the output");
    audio.close();
    if (auto status = audio.open(); !status) return status;
    return checkAudio(audio);
}
}

int main() {
    if (auto status = checkDevice(); !status) {
        std::fprintf(stderr, "%s\n", status.error().c_str());
        return 1;
    }
    return 0;
}
