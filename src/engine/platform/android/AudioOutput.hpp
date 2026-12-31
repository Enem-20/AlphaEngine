#pragma once

#include <Alpha/Contracts/Result.hpp>
#include <cstdint>

namespace Alpha::Engine::Android {

// Called from the activity thread. Retain the pause state even before the
// first upload, when there is no player yet.
void audioPaused(bool paused) noexcept;

class AudioOutput {
    friend void audioPaused(bool) noexcept;
    struct Sink;
    Sink* sink_{};
public:
    static constexpr unsigned rate = 48000, frames = 240, channels = 2;
    using Render = void (*)(void*, std::int16_t*, unsigned) noexcept;

    AudioOutput() = default;
    AudioOutput(const AudioOutput&) = delete;
    AudioOutput& operator=(const AudioOutput&) = delete;
    ~AudioOutput();
    [[nodiscard]] Status open(void* context, Render render);
};

}
