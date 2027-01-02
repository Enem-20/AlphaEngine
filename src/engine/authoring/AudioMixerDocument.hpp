#pragma once
#include <Alpha/Engine/AudioMixer.hpp>
#include <Alpha/Json/Json.hpp>

namespace Alpha::Engine::Authoring {
struct AudioMixerDocument {
    static constexpr auto& names = AudioGroups::labels;
    static constexpr const char* source = "assets/audio/main.mixer.json";
    static constexpr const char* output = "assets/audio/main.mix";
    static constexpr const char* alternate = "assets/audio/alternate.mixer.json";
    static constexpr const char* alternateOutput = "assets/audio/alternate.mix";
    static Result<std::string> encode(const AudioMixer& m) {
        if (!m.valid()) return fail("Invalid mixer bus");
        Json::Object root{{"version", 1}};
        for (unsigned i = 0; i <= AudioMixer::groups; ++i) {
            auto& b = i ? m.buses[i - 1] : m.master;
            root[names[i]] = Json::Object{{"gain", b.gain},   {"pitch", b.pitch}, {"pan", b.pan},  {"echo", b.echo},
                                          {"delay", b.delay}, {"mute", b.mute},   {"solo", b.solo}};
        }
        return Json::Codec{}.serialize(root);
    }
    static Result<AudioMixer> decode(std::string_view data) {
        auto json = Json::Codec{}.parse(data);
        if (!json) return fail(json.error());
        auto* version = json->find("version");
        if (!version || !version->getIf<std::int64_t>() || *version->getIf<std::int64_t>() != 1)
            return fail("Unknown mixer document version");
        AudioMixer m;
        for (unsigned i = 0; i <= AudioMixer::groups; ++i) {
            auto& b = i ? m.buses[i - 1] : m.master;
            auto* values = json->find(names[i]);
            if (!values || !values->getIf<Json::Object>()) return fail("Missing audio bus");
            auto scalar = [&](const char* key, float& out) {
                auto* item = values->find(key);
                if (!item) return false;
                if (auto* value = item->getIf<double>())
                    out = float(*value);
                else if (auto* value = item->getIf<std::int64_t>())
                    out = float(*value);
                else
                    return false;
                return true;
            };
            auto flag = [&](const char* key, bool& out) {
                auto* item = values->find(key);
                if (!item || !item->getIf<bool>()) return false;
                out = *item->getIf<bool>();
                return true;
            };
            if (!scalar("gain", b.gain) || !scalar("pitch", b.pitch) || !scalar("pan", b.pan) ||
                !scalar("echo", b.echo) || !scalar("delay", b.delay) || !flag("mute", b.mute) || !flag("solo", b.solo))
                return fail("Invalid audio bus field");
        }
        if (!m.valid()) return fail("Audio bus parameter outside allowed range");
        return m;
    }
};

// Deterministic host-side import into the same 64-byte aligned format used by both backends.
struct AudioClipImport {
    unsigned rate{};
    std::string adpcm;

    static Result<AudioClipImport> wave(std::string_view data) {
        auto word = [&](std::size_t i) {
            return unsigned((unsigned char)data[i]) | unsigned((unsigned char)data[i + 1]) << 8;
        };
        auto dword = [&](std::size_t i) { return word(i) | (word(i + 2) << 16); };
        if (data.size() < 12 || data.substr(0, 4) != "RIFF" || data.substr(8, 4) != "WAVE" ||
            dword(4) != data.size() - 8)
            return fail("Expected a RIFF WAVE file");
        unsigned rate = 0, channels = 0;
        std::size_t offset = 0, length = 0;
        for (std::size_t p = 12; p + 8 <= data.size();) {
            const auto type = data.substr(p, 4);
            auto size = dword(p + 4);
            p += 8;
            if (size > data.size() - p) return fail("Truncated WAVE chunk");
            if (type == "fmt ") {
                if (size < 16 || word(p) != 1 || word(p + 14) != 16) return fail("Choose PCM16 WAV");
                channels = word(p + 2);
                rate = dword(p + 4);
                if (channels < 1 || channels > 2 || word(p + 12) != channels * 2 || rate < 44 || rate > 176399)
                    return fail("Expected mono or stereo PCM16 WAV");
            } else if (type == "data") {
                offset = p;
                length = size;
            }
            p += size + (size & 1);
        }
        if (!rate || !length || length % (2 * channels)) return fail("Invalid WAVE sample data");
        auto frames = length / (channels * 2);
        const auto blocks = (frames + 27) / 28;
        if (blocks > (0x80000 - 0x1040) / 16) return fail("Clip exceeds SPU capacity");
        AudioClipImport result{rate, std::string(((blocks + 3) / 4) * 64, '\0')};
        for (unsigned i = 0; i < blocks; ++i) {
            auto* block = reinterpret_cast<unsigned char*>(result.adpcm.data()) + i * 16;
            int pcm[28]{}, peak = 0;
            for (unsigned j = 0; j < 28 && i * 28 + j < frames; ++j) {
                for (unsigned c = 0; c < channels; ++c, offset += 2)
                    pcm[j] += std::int16_t(word(offset));
                pcm[j] /= int(channels);
                peak = std::max(peak, std::abs(pcm[j]));
            }
            unsigned shift = 0;
            while (shift < 12 && peak <= (7 * (2048 >> shift)))
                ++shift;
            block[0] = shift;
            block[1] = i + 1 == blocks;
            for (unsigned j = 0; j < 28; ++j) {
                int q = std::clamp(int(std::round(float(pcm[j]) / float(4096 >> shift))), -8, 7);
                block[2 + j / 2] |= (q & 15) << ((j % 2) * 4);
            }
        }
        return result;
    }
};
} // namespace Alpha::Engine::Authoring
