#pragma once

#include <Alpha/Engine/Audio.hpp>

namespace Alpha::Engine::MegaDrive::audio {
inline constexpr unsigned sampleCycles = 174; // Z80 inner loop, excluding 13 cycles per delay iteration
bool initialize() noexcept;
void shutdown() noexcept;
void pitch(unsigned slot, Word period) noexcept;
void noise(Noise frequency) noexcept;
void gain(unsigned slot, Byte volume) noexcept;
void pan(unsigned slot, Pan direction) noexcept;
void keyOn(unsigned slot, Word frequency, Sound sound, Byte volume) noexcept;
void keyOff(unsigned slot) noexcept;
void upload(Word address, const Byte* pcm, Word bytes, Byte volume) noexcept;
void pcmGain(Byte volume) noexcept;
void play(Word address, Word bytes, Byte delay, Pan direction, Byte volume) noexcept;
bool finished() noexcept;
void stop() noexcept;
}
