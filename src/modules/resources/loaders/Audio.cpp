#include <Alpha/Engine/Asset.hpp>
#include <Alpha/Engine/Module.hpp>
#include <ResourceMemory.hpp>
#ifdef ALPHA_AUDIO_PLAYBACK
#  include "../audio-api/Audio.hpp"
#  include "../Playback.hpp"
#endif

#define DR_WAV_NO_STDIO
#define DR_WAV_IMPLEMENTATION
#include <dr_wav.h>

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstring>
#include <memory>
#include <new>
#include <span>

namespace {
using namespace Alpha::Engine;
using Bytes = std::span<const drwav_uint8>;

struct OwnedAudio {
    ResourceBlock storage;
    AudioClip asset;
};

Result<Bytes> sampleData(Bytes bytes) {
    if (bytes.size() < 12 || !drwav_fourcc_equal(bytes.data(), "RIFF") ||
        !drwav_fourcc_equal(bytes.data() + 8, "WAVE") ||
        drwav_bytes_to_u32(bytes.data() + 4) != bytes.size() - 8)
        return fail("Invalid RIFF/WAVE header");

    bool hasFormat = false;
    Bytes samples;
    bytes = bytes.subspan(12);
    while (!bytes.empty()) {
        if (bytes.size() < 8) return fail("Truncated WAV chunk header");
        const bool isFormat = drwav_fourcc_equal(bytes.data(), "fmt ");
        const bool isData = drwav_fourcc_equal(bytes.data(), "data");
        const auto size = drwav_bytes_to_u32(bytes.data() + 4);
        bytes = bytes.subspan(8);
        if (size > bytes.size()) return fail("Truncated WAV chunk");
        if (isFormat) {
            if (hasFormat) return fail("Duplicate WAV format");
            if (size != 16 && (size < 18 || drwav_bytes_to_u16(bytes.data() + 16) != size - 18))
                return fail("Invalid WAV format length");
            hasFormat = true;
        } else if (isData) {
            if (!hasFormat || !size || !samples.empty()) return fail("Invalid WAV data chunk");
            samples = bytes.first(size);
        }
        bytes = bytes.subspan(size);
        if (size % 2) {
            if (bytes.empty() && isData) break;
            if (bytes.empty()) return fail("Missing WAV chunk padding");
            bytes = bytes.subspan(1);
        }
    }
    if (samples.empty()) return fail("Missing WAV sample data");
    return samples;
}

Result<std::unique_ptr<OwnedAudio>> decode(std::span<const std::byte> bytes, AssetDecodeContext& context) {
    auto samples = sampleData({reinterpret_cast<const drwav_uint8*>(bytes.data()), bytes.size()});
    if (!samples) return std::unexpected(std::move(samples).error());

    drwav wav{};
    if (!drwav_init_memory(&wav, bytes.data(), bytes.size(), nullptr)) return fail("Invalid WAV header");
    std::unique_ptr<drwav, decltype(&drwav_uninit)> close(&wav, drwav_uninit);
    const auto& fmt = wav.fmt;
    const auto bits = fmt.bitsPerSample;
    const bool floating = wav.translatedFormatTag == DR_WAVE_FORMAT_IEEE_FLOAT && bits == 32;
    const bool pcm = wav.translatedFormatTag == DR_WAVE_FORMAT_PCM &&
                     (bits == 8 || bits == 16 || bits == 24 || bits == 32);
    if (!pcm && !floating) return fail("Unsupported WAV sample format");

    const auto width = bits / 8u;
    if (fmt.blockAlign != fmt.channels * width ||
        fmt.avgBytesPerSec != static_cast<std::uint64_t>(fmt.sampleRate) * fmt.blockAlign ||
        samples->size() % fmt.blockAlign || samples->size() / fmt.blockAlign != wav.totalPCMFrameCount)
        return fail("Invalid WAV frame size or sample rate");

    constexpr std::size_t maxBytes = 256u << 20;
    const auto count = samples->size() / width;
    if (count > maxBytes / sizeof(float)) return fail("WAV clip too large");
    if (fmt.formatTag == DR_WAVE_FORMAT_EXTENSIBLE) {
        constexpr drwav_uint8 suffix[]{0, 0, 0, 0, 0x10, 0, 0x80, 0, 0, 0xaa, 0, 0x38, 0x9b, 0x71};
        if (std::memcmp(fmt.subFormat + 2, suffix, sizeof(suffix))) return fail("Invalid WAV subtype GUID");
        if (fmt.channelMask && std::popcount(fmt.channelMask) != fmt.channels)
            return fail("Invalid WAV channel mask");
        const auto valid = fmt.validBitsPerSample;
        if (!valid || valid > bits || (floating && valid != bits)) return fail("Invalid WAV valid bits");
        const auto padding = static_cast<unsigned>(bits - valid);
        for (unsigned byte = 0; byte * 8 < padding; ++byte) {
            const auto mask = (1u << std::min(padding - byte * 8, 8u)) - 1;
            for (std::size_t i = byte; i < samples->size(); i += width)
                if ((*samples)[i] & mask) return fail("Nonzero WAV sample padding");
        }
    }

    std::unique_ptr<OwnedAudio> clip(new (std::nothrow) OwnedAudio);
    if (!clip) return context.transient("Cannot allocate WAV clip");
    const ResourceMemory fallback;
    const auto& allocator = context.memory ? *context.memory : fallback;
    auto storage = allocator.allocate(count * sizeof(float), alignof(float));
    if (!storage) return context.transient(std::move(storage).error());
    clip->storage = std::move(*storage);
    std::span output(reinterpret_cast<float*>(clip->storage.data()), count);
    if (drwav_read_pcm_frames_f32(&wav, wav.totalPCMFrameCount, output.data()) != wav.totalPCMFrameCount)
        return fail("Incomplete WAV samples");
    if (floating) {
        for (float& sample : output) {
            if (!std::isfinite(sample)) return fail("Non-finite WAV sample");
            sample = std::clamp(sample, -1.f, 1.f);
        }
    }
    clip->asset = {wav.sampleRate, wav.channels, output};
    return clip;
}

}

#if defined(ALPHA_AUDIO_PLAYBACK) && ALPHA_DOCUMENT_FORMATS
void Audio::Settings::onApply(void* state) const noexcept {
    static_cast<Alpha::Engine::detail::AudioPlayback*>(state)->setVolume(static_cast<float>(volume));
}
#endif

#ifdef ALPHA_AUDIO_PLAYBACK
bool Audio::play(const Alpha::Engine::NativeContext& context, const std::string& path) noexcept {
    auto& playback = *static_cast<Alpha::Engine::detail::AudioPlayback*>(context.state);
    auto status = playback.play(path);
    if (!status) context.host.log(context.host.context, ("Audio.play: " + status.error()).c_str());
    return status.has_value();
}
#endif

namespace {
constexpr AssetModule assets{
    assetDecoder<decode>(".wav"),
#ifdef ALPHA_AUDIO_PLAYBACK
    {
        .create = [](const Host* host) noexcept -> void* {
            return new (std::nothrow) detail::AudioPlayback(*host);
        },
        .destroy = [](void* state) noexcept { delete static_cast<detail::AudioPlayback*>(state); },
        .phase = Phase::MainThread,
        .update = [](void* state, float) noexcept { static_cast<detail::AudioPlayback*>(state)->collect(); },
    }
#endif
};
}
