#include "AudioHardware.hpp"

namespace Alpha::Engine::MegaDrive {
namespace {
GameAudio* owner;
unsigned bankNumber, sequence;

constexpr bool validPan(Pan direction) {
    return direction == Pan::Left || direction == Pan::Right || direction == Pan::Center;
}

Word divider(Word hz, bool pal) {
    const unsigned base = pal ? 110840 : 111861; // PSG clock / 32
    return Word((base + hz / 2) / hz);
}

Word frequency(Word hz, bool pal) {
    // F-number = hz * 144 * 2^21 / (YM clock * 2^block), with the factor in Q10.
    unsigned value = hz * unsigned(pal ? 40687 : 40315);
    Word block = 0;
    while (value >= (2048u << 10) - 512) {
        value >>= 1;
        ++block;
    }
    return Word((block << 11) | ((value + 512) >> 10));
}
}

bool GameAudio::open(bool silent) noexcept {
    if (bank_ || (!silent && owner)) return false;
    silent_ = silent;
    pal_ = false;
    if (!silent) {
        owner = this;
        pal_ = audio::initialize();
    }
    next_ = 8192 - sampleCapacity;
    if (++bankNumber == 0) ++bankNumber;
    bank_ = bankNumber;
    return true;
}

void GameAudio::close() noexcept {
    if (!bank_) return;
    stopAll();
    if (!silent_) {
        audio::shutdown();
        owner = nullptr;
    }
    bank_ = 0;
}

AudioVoice GameAudio::claim(unsigned first, unsigned last, Word ticks) noexcept {
    unsigned slot = first;
    for (unsigned i = first; i <= last; ++i) {
        if (!(active_ & (1u << i))) {
            slot = i;
            break;
        }
        // Compare unsigned ages so a wrapped ticket remains newer.
        if ((sequence | 15) - channels_[i].ticket > (sequence | 15) - channels_[slot].ticket) slot = i;
    }
    if (active_ & (1u << slot)) release(slot);
    sequence += 16;
    if (!sequence) sequence = 16;
    const unsigned ticket = sequence | slot;
    channels_[slot] = {ticket, ticks};
    active_ |= 1u << slot;
    if (ticks) timed_ |= 1u << slot;
    return {ticket};
}

AudioVoice GameAudio::start(Sound sound, Byte volume) noexcept {
    if (!bank_ || volume > 15) return {};
    switch (sound.source) {
    case Sound::Source::Tone: {
        if (sound.from < 110 || sound.from > 20000 || sound.to < 110 || sound.to > 20000) return {};
        const auto voice = claim(0, noise - 1, sound.ticks);
        const unsigned slot = voice.ticket & 15;
        const Word period = divider(sound.from, pal_);
        auto& tone = tones_[slot];
        tone = {int(period) << 16, 0};
        if (sound.ticks > 1 && sound.from != sound.to)
            tone.step = ((int(divider(sound.to, pal_)) << 16) - tone.period) / (sound.ticks - 1);
        if (!silent_) {
            audio::pitch(slot, period);
            audio::gain(slot, volume);
        }
        return voice;
    }
    case Sound::Source::Noise: {
        if (sound.from == 3 || sound.from > 6) return {};
        const auto voice = claim(noise, noise, sound.ticks);
        if (!silent_) {
            audio::noise(Noise(sound.from));
            audio::gain(noise, volume);
        }
        return voice;
    }
    case Sound::Source::FM: {
        if (!sound.from || sound.from > 5100 || !sound.ratio || sound.ratio > 15 || sound.brightness > 15 ||
            !validPan(sound.pan)) return {};
        const auto voice = claim(fm, pcm_ ? dac - 1 : dac, sound.ticks);
        if (!silent_) audio::keyOn(voice.ticket & 15, frequency(sound.from, pal_), sound, volume);
        return voice;
    }
    }
    return {};
}

Sample GameAudio::uploadPcm(const Byte* pcm, unsigned bytes, Byte volume) noexcept {
    if (!bank_ || !pcm || !bytes || bytes > 8192u - next_ || volume > 15 || pcm_) return {};
    if (!silent_) audio::upload(next_, pcm, Word(bytes), volume);
    Sample sample;
    sample.bank_ = bank_;
    sample.address_ = next_;
    sample.bytes_ = Word(bytes);
    sample.rate_ = 8000;
    next_ += bytes;
    return sample;
}

Sample GameAudio::uploadSound(const void* adpcm, unsigned bytes, unsigned sourceRate, Byte volume) noexcept {
    if (!bank_ || !adpcm || !bytes || bytes % 64 || volume > 15 || pcm_ || sourceRate < 4000 || sourceRate > 64000)
        return {};
    const Byte shift = sourceRate > 32000 ? 2 : sourceRate > 16000 ? 1 : 0;
    const Word output = Word(28 >> shift);
    unsigned available = 8192u - next_;
    const auto* data = static_cast<const Byte*>(adpcm);
    unsigned blocks = 0;
    for (unsigned i = 0; i < bytes; i += 16) {
        if ((data[i] >> 4) > 4 || (data[i] & 15) > 12 || available < output) return {};
        available -= output;
        if (data[i + 1] & 1) {
            if (data[i + 1] & 2) return {};
            blocks = i / 16 + 1;
            break;
        }
    }
    if (!blocks) return {};
    Sample sample;
    sample.bank_ = bank_;
    sample.address_ = next_;
    sample.bytes_ = Word(blocks * output);
    sample.rate_ = Word(sourceRate);
    sample.shift_ = shift;
    if (!silent_) {
        // Same predictors as the desktop SPU decoder. Average groups of 1, 2 or
        // 4 samples before converting to unsigned 8-bit. No full-size PCM buffer.
        static constexpr short filters[][2]{{0, 0}, {60, 0}, {115, -52}, {98, -55}, {122, -60}};
        // Every byte passed to upload is written below. Reuse the scratch
        // array instead of clearing 28 bytes for every compressed block.
#if __has_cpp_attribute(indeterminate)
        [[indeterminate]]
#endif
        Byte pcm[28];
        short previous = 0, older = 0;
        for (unsigned block = 0; block < blocks; ++block, data += 16) {
            const auto& filter = filters[data[0] >> 4];
            const short scale = short(4096 >> (data[0] & 15));
            unsigned n = 0;
            for (unsigned j = 0; j < output; ++j) {
                int sum = 0;
                for (unsigned k = 0; k < (1u << shift); ++k, ++n) {
                    const int code = (data[2 + n / 2] >> ((n & 1) * 4)) & 15;
                    const int predictor = (data[0] >> 4) ? (previous * filter[0] + older * filter[1] + 32) >> 6 : 0;
                    const int value = short((code ^ 8) - 8) * scale + predictor; // sign-extend the nibble
                    older = previous;
                    previous = value < -32768 ? -32768 : value > 32767 ? 32767 : value;
                    sum += previous;
                }
                pcm[j] = Byte(128 + (sum >> (8 + shift)));
            }
            audio::upload(Word(next_ + block * output), pcm, output, volume);
        }
    }
    next_ += sample.bytes_;
    return sample;
}

AudioVoice GameAudio::start(Sample sample, unsigned rate, Pan direction) noexcept {
    return sampleVoice(sample, rate, direction, 15);
}

AudioVoice GameAudio::sampleVoice(Sample sample, unsigned rate, Pan direction, Byte volume) noexcept {
    if (!bank_ || sample.bank_ != bank_ || !validPan(direction)) return {};
    rate >>= sample.shift_;
    if (rate < 4000 || rate > 16000) return {};
    // The hardware reports completion asynchronously. Silent playback uses frame time.
    const Word ticks = silent_ ? Word((sample.bytes_ * (pal_ ? 50u : 60u) + rate - 1) / rate) : 0;
    const auto voice = claim(dac, dac, ticks);
    pcm_ = true;
    if (!silent_) {
        const unsigned cycles = ((pal_ ? 3546895u : 3579545u) + rate / 2) / rate;
        audio::play(sample.address_, sample.bytes_, Byte((cycles - audio::sampleCycles + 6) / 13), direction, volume);
    }
    return voice;
}

bool GameAudio::owns(AudioVoice voice) const noexcept {
    const unsigned slot = voice.ticket & 15;
    return slot <= dac && (active_ & (1u << slot)) && channels_[slot].ticket == voice.ticket;
}

void GameAudio::level(AudioVoice voice, Byte volume) noexcept {
    if (!owns(voice) || volume > 15 || silent_) return;
    const unsigned slot = voice.ticket & 15;
    if (slot == dac && pcm_) audio::pcmGain(volume);
    else audio::gain(slot, volume);
}

bool GameAudio::mix(AudioVoice voice, Byte volume) noexcept {
    const unsigned slot = voice.ticket & 15;
    if (!owns(voice) || volume > 15 || (slot == dac && pcm_)) return false;
    if (!silent_) audio::gain(slot, volume);
    return true;
}

bool GameAudio::pan(AudioVoice voice, Pan direction) noexcept {
    const unsigned slot = voice.ticket & 15;
    if (!owns(voice) || slot < fm || !validPan(direction)) return false;
    if (!silent_) audio::pan(slot, direction);
    return true;
}

void GameAudio::release(unsigned slot) noexcept {
    if (slot == dac && pcm_) {
        if (!silent_) audio::stop();
        pcm_ = false;
    } else if (!silent_) {
        if (slot < fm) audio::gain(slot, 0);
        else audio::keyOff(slot);
    }
    const Word mask = Word(~(1u << slot));
    active_ &= mask;
    timed_ &= mask;
}

void GameAudio::stop(AudioVoice& voice) noexcept {
    if (owns(voice)) release(voice.ticket & 15);
    voice = {};
}

void GameAudio::stopAll() noexcept {
    for (unsigned i = 0; active_; ++i)
        if (active_ & (1u << i)) release(i);
}

void GameAudio::update() noexcept {
    if (pcm_ && !silent_ && audio::finished()) release(dac);
    for (unsigned slot = 0, bits = timed_; bits; ++slot, bits >>= 1) {
        if (!(bits & 1)) continue;
        if (!--channels_[slot].ticks) {
            release(slot);
        } else if (slot < noise && !silent_ && tones_[slot].step) {
            auto& tone = tones_[slot];
            tone.period += tone.step;
            audio::pitch(slot, Word((tone.period + 0x8000) >> 16));
        }
    }
}
}
