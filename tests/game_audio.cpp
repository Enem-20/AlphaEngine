#include <Alpha/Engine/GameAudio.hpp>
#include <SDL3/SDL_init.h>
#include <memory>

using namespace Alpha::Engine;

static int run(bool silent) {
    GameAudio audio;
    alignas(4) unsigned char samples[8][16]{};
    if (audio.uploadSound(samples, sizeof(samples))) return 1;
    if (!audio.open(silent) || audio.open(silent)) return 2;
    if (bool(SDL_WasInit(SDL_INIT_AUDIO)) != !silent) return 14;
    if (audio.uploadSound(samples, sizeof(samples))) return 3;
    for (unsigned i = 0; i < 8; ++i) {
        samples[i][0] = (i % 5) * 16 + 4;
        samples[i][2] = 0x7f;
    }
    samples[7][1] = 1;
    if (audio.uploadSound(samples, 16) || audio.uploadSound(nullptr, 64) ||
        audio.uploadSound(samples, 0x80000)) return 4;
    auto first = audio.uploadSound(samples, sizeof(samples));
    auto second = audio.uploadSound(samples, sizeof(samples));
    if (!first || !second || first->address == second->address) return 5;
    if (audio.play(Sound{first->address + 64}, 44100) || audio.play(*second, 0) ||
        audio.play(*first, 44100, 0x4000) || audio.play(Sound{~0u}, 22050)) return 6;
    for (unsigned i = 0; i < 27; ++i)
        if (!audio.play(i % 2 ? *first : *second, 11025 + i * 512)) return 7;
    audio.close();
    if (audio.play(*first, 11025)) return 8;
    if (!audio.open(silent) || audio.play(*first, 11025)) return 9;
    return 0;
}

static int deferred(bool silent) {
    std::shared_ptr<GameAudio> storage;
    auto& audio = detail::desktopAudio(storage, silent);
    alignas(4) unsigned char samples[4][16]{};
    // Invalid data must not open a stream. A valid upload can still retry.
    if (audio.uploadSound(samples, sizeof(samples)) || SDL_WasInit(SDL_INIT_AUDIO)) return 15;
    samples[3][1] = 1;
    auto sound = audio.uploadSound(samples, sizeof(samples));
    if (!sound || audio.open(silent)) return 10;
    if (bool(SDL_WasInit(SDL_INIT_AUDIO)) != !silent) return 16;
    auto& again = detail::desktopAudio(storage, silent);
    if (&again != &audio || !again.play(*sound, 22050)) return 11;
    audio.close();
    if (audio.uploadSound(samples, sizeof(samples)) || SDL_WasInit(SDL_INIT_AUDIO)) return 12;

    std::shared_ptr<GameAudio> invalid;
    auto& unused = detail::desktopAudio(invalid, silent);
    if (unused.uploadSound(nullptr, 64)) return 17;
    unused.close();
    if (SDL_WasInit(SDL_INIT_AUDIO)) return 18;

    std::shared_ptr<GameAudio> manual;
    auto& unopened = detail::desktopAudio(manual, silent);
    if (!unopened.open(true) || !unopened.uploadSound(samples, sizeof(samples))) return 13;
    return 0;
}

int main() {
    for (bool silent : {true, false}) {
        if (const int failed = run(silent)) return failed;
        if (const int failed = deferred(silent)) return failed;
    }
    return 0;
}
