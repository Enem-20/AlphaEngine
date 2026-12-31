#include "AudioOutput.hpp"
#include <Alpha/Engine/GameAudio.hpp>
#include <algorithm>
#include <atomic>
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

namespace {
using Android::AudioOutput;

struct Clip {
    std::unique_ptr<std::int16_t[]> pcm;
    unsigned length{};
};

Status decode(Clip& clip, const unsigned char* data, unsigned blocks) {
    constexpr int coefficients[][2]{{0, 0}, {60, 0}, {115, -52}, {98, -55}, {122, -60}};
    const unsigned count = blocks * 28;
    std::unique_ptr<std::int16_t[]> pcm(new (std::nothrow) std::int16_t[count + 1]);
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
    pcm[count] = pcm[count - 1]; // Safe lookahead for interpolation at the tail.
    clip = {std::move(pcm), count};
    return {};
}

struct Command {
    const std::int16_t* pcm{};
    unsigned length{}, step{}, left{}, right{}, generation{};
};

// Single producer (game) and single consumer (audio). Each owns one slot,
// exchanging it with the middle slot. The game can overwrite pending updates
// without ever waiting for the callback, including during a long pause.
struct Voice {
    static_assert(std::atomic<unsigned>::is_always_lock_free);
    static constexpr unsigned dirty = 4;
    Command commands[3]{};
    std::atomic<unsigned> middle{1};
    Command latest{};
    unsigned writer{};
    unsigned reader{2};
    std::uint64_t position{};

    void publish() noexcept {
        commands[writer] = latest;
        writer = middle.exchange(writer | dirty, std::memory_order_acq_rel) & ~dirty;
    }

    void add(int* sums, unsigned frames) noexcept {
        if (middle.load(std::memory_order_acquire) & dirty) {
            const unsigned generation = commands[reader].generation;
            reader = middle.exchange(reader, std::memory_order_acq_rel) & ~dirty;
            if (generation != commands[reader].generation) position = 0;
        }
        const auto& v = commands[reader];
        const unsigned start = unsigned(position >> 16);
        if (!v.pcm || start >= v.length) return;
        if (v.step == 65536) {
            const unsigned count = std::min(frames, v.length - start);
            for (unsigned i = 0; i < count; ++i) {
                const int sample = v.pcm[start + i];
                sums[2*i] += sample * int(v.left) >> 14;
                sums[2*i+1] += sample * int(v.right) >> 14;
            }
            position += std::uint64_t(count) << 16;
            return;
        }
        for (unsigned i = 0; i < frames; ++i) {
            const unsigned index = unsigned(position >> 16);
            if (index >= v.length) break;
            const int a = v.pcm[index], b = v.pcm[index + 1], f = int(position & 0xffff);
            const int sample = a + int((std::int64_t(b - a) * f) >> 16);
            sums[2*i] += sample * int(v.left) >> 14;
            sums[2*i+1] += sample * int(v.right) >> 14;
            position += v.step;
        }
    }
};
}

struct GameAudio::State {
    // Allocate metadata only for occupied regions of the SPU address space.
    // Samples never move, including when a new region is populated mid-play.
    static constexpr unsigned pageSize = 64;
    std::unique_ptr<Clip[]> bank[storage / transferSize / pageSize];
    Voice active[voices];
    AudioOutput output; // Stop callbacks before destroying voices and clips.

    static void render(void* context, std::int16_t* output, unsigned frames) noexcept {
        auto& state = *static_cast<State*>(context);
        while (frames) {
            const unsigned count = std::min(frames, AudioOutput::frames);
            int sums[AudioOutput::frames * AudioOutput::channels]{};
            for (auto& voice : state.active) voice.add(sums, count);
            for (unsigned i = 0; i < count * AudioOutput::channels; ++i)
                *output++ = std::int16_t(std::clamp(sums[i], -32768, 32767));
            frames -= count;
        }
    }
};

Status GameAudio::activate() {
    auto state = std::unique_ptr<State>(new (std::nothrow) State);
    if (!state) return fail("Audio allocation failed");
    if (auto status = state->output.open(state.get(), State::render); !status) return status;
    state_ = state.release();
    return {};
}

Status GameAudio::transfer(const void* adpcm, unsigned, unsigned blocks) {
    if (!state_) {
        if (auto status = activate(); !status) return status;
    }
    const unsigned index = next_ / transferSize;
    auto& page = state_->bank[index / State::pageSize];
    if (!page) {
        page.reset(new (std::nothrow) Clip[State::pageSize]);
        if (!page) return fail("Audio bank allocation failed");
    }
    return decode(page[index % State::pageSize], static_cast<const unsigned char*>(adpcm), blocks);
}

Status GameAudio::trigger(unsigned slot, Sound sound, unsigned rate, unsigned left, unsigned right) {
    const unsigned index = sound.address / transferSize;
    const auto& clip = state_->bank[index / State::pageSize][index % State::pageSize];
    auto& voice = state_->active[slot];
    const unsigned step = unsigned(((std::uint64_t(rate) << 16) + AudioOutput::rate / 2) / AudioOutput::rate);
    voice.latest = {clip.pcm.get(), clip.length, step, left, right, voice.latest.generation + 1};
    voice.publish();
    return {};
}

void GameAudio::levels(unsigned slot, unsigned left, unsigned right) {
    auto& voice = state_->active[slot];
    voice.latest.left = left;
    voice.latest.right = right;
    voice.publish();
}

void GameAudio::release(unsigned slot) {
    auto& voice = state_->active[slot];
    voice.latest.pcm = nullptr;
    voice.publish();
}

void GameAudio::deactivate() {
    delete state_;
    state_ = nullptr;
}

}
