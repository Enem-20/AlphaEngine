#include "Check.hpp"
#include <Alpha/Engine/Asset.hpp>
#include <Alpha/Engine/Runtime.hpp>

#include <algorithm>
#include <bit>
#include <cstdint>
#include <filesystem>
#include <initializer_list>
#include <string>

using namespace Alpha::Engine;
namespace fs = std::filesystem;

namespace {

std::string little(unsigned width, std::initializer_list<std::uint32_t> words) {
    std::string bytes;
    for (auto word : words) {
        for (unsigned i = 0; i < width; ++i) bytes += static_cast<char>(word >> (8 * i));
    }
    return bytes;
}

std::string chunk(std::string tag, const std::string& bytes) {
    tag += little(4, {static_cast<std::uint32_t>(bytes.size())}) + bytes;
    if (bytes.size() % 2) tag += '\0';
    return tag;
}

std::string riff(const std::string& chunks) {
    return "RIFF" + little(4, {static_cast<std::uint32_t>(chunks.size() + 4)}) + "WAVE" + chunks;
}

std::string format(unsigned bits, unsigned channels = 1, unsigned encoding = 1, unsigned rate = 48000) {
    const auto frame = channels * (bits / 8);
    return little(2, {encoding, channels}) + little(4, {rate, rate * frame}) + little(2, {frame, bits});
}

std::string wave(const std::string& fmt, const std::string& samples) {
    return riff(chunk("fmt ", fmt) + chunk("data", samples));
}

}

int main(int argc, char** argv) {
    CHECK(argc == 3);
    const fs::path root = "audio-test";
    auto write = [&](const std::string& name, const std::string& bytes) {
        MUST(writeDocumentFile(root / name, bytes));
    };
    const auto pcm8 = little(1, {0, 128, 255});
    write("unloaded.wav", wave(format(8), pcm8));
    auto runtime = MUST(Runtime::create({.workers = 3, .assetRoot = root, .headless = true}));
    MUST(runtime.loadModule(argv[1]));
    CHECK_ERROR(runtime.resources().load<AudioClip>("unloaded.wav"));
    MUST(runtime.loadModule(argv[2]));
#if ALPHA_DOCUMENT_FORMATS && defined(ALPHA_TEST_PLAYBACK)
    struct Mixer { double volume; };
    auto volume = [&] { return MUST(MUST(runtime.currentSettings()).get<Mixer>("audio")).volume; };
    CHECK(volume() == 1.0);
    auto options = MUST(runtime.currentSettings());
    for (double gain : {0.0, 1.0, 0.75}) {
        MUST(options.set("audio", Mixer{gain}));
        MUST(runtime.applySettings(options));
        CHECK(volume() == gain);
    }
    options.graphics.maxFps = 90;
    for (double gain : {-0.1, 1.1}) {
        MUST(options.set("audio", Mixer{gain}));
        CHECK_ERROR(runtime.applySettings(options));
        CHECK(volume() == 0.75 && runtime.settings().maxFps() == 0);
    }
    MUST(options.set("audio", true));
    CHECK_ERROR(runtime.applySettings(options));
    CHECK(volume() == 0.75);
#elif ALPHA_DOCUMENT_FORMATS
    CHECK(!MUST(runtime.currentSettings()).game.contains("audio"));
#endif
    auto verify = [&](const std::string& name, const std::string& bytes, unsigned channels,
                      std::initializer_list<float> expected) {
        write(name, bytes);
        auto clip = MUST(runtime.resources().load<AudioClip>(name));
        CHECK(clip->channels == channels && clip->sampleRate == 48000);
        CHECK(clip->frames() == expected.size() / channels);
        CHECK(std::ranges::equal(clip->samples, expected));
    };

    verify("mono.wav", riff(chunk("JUNK", "abc") + chunk("fmt ", format(8)) +
                            chunk("data", pcm8) + chunk("LIST", "INFO")),
           1, {-1, 0, 127.f / 128});
    verify("odd.wav", riff(chunk("fmt ", format(8)) + "data" + little(4, {3}) + pcm8),
           1, {-1, 0, 127.f / 128});
    const auto stereo = wave(format(16, 2), little(2, {0x8000, 0x7fff, 0x4000, 0xc000, 1, 0xffff}));
    verify("stereo.wav", stereo, 2, {-1, 32767.f / 32768, 0.5f, -0.5f, 0x1p-15f, -0x1p-15f});
    verify("pcm24.wav", wave(format(24), little(3, {0x800000, 0x7fffff, 1, 0xffffff})),
           1, {-1, 8388607.f / 8388608, 0x1p-23f, -0x1p-23f});
    verify("pcm32.wav", wave(format(32), little(4, {0x80000000, 0x40000000, 0xffffffff})),
           1, {-1, 0.5f, -0x1p-31f});

    const auto ieee = format(32, 2, 3) + little(2, {0});
    const auto floats = little(4, {std::bit_cast<std::uint32_t>(-0.25f), std::bit_cast<std::uint32_t>(0.5f),
                                   std::bit_cast<std::uint32_t>(-2.f), std::bit_cast<std::uint32_t>(2.f)});
    verify("float.wav", riff(chunk("fmt ", ieee) + chunk("fact", little(4, {2})) + chunk("data", floats)),
           2, {-0.25f, 0.5f, -1, 1});
    const auto extended = format(32, 2, 0xfffe) + little(2, {22, 24}) +
        little(4, {3, 1, 0x00100000, 0xaa000080, 0x719b3800});
    verify("extensible.wav", wave(extended, little(4, {0xffffff00, 0x40000000})), 2, {-0x1p-23f, 0.5f});
    auto pcm20 = extended;
    pcm20[18] = 20;
    verify("pcm20.wav", wave(pcm20, little(4, {0xfffff000, 0x40000000})), 2, {-0x1p-19f, 0.5f});
    auto extendedFloat = extended;
    extendedFloat[18] = 32;
    extendedFloat[24] = 3;
    verify("extensible-float.wav", wave(extendedFloat, floats), 2, {-0.25f, 0.5f, -1, 1});

    unsigned serial = 0;
    auto reject = [&](const std::string& bytes) {
        const auto name = "bad-" + std::to_string(serial++) + ".wav";
        write(name, bytes);
        CHECK_ERROR(runtime.resources().load<AudioClip>(name));
    };
    reject("RIFF");
    reject("RIFX" + stereo.substr(4));
    reject(stereo.substr(0, stereo.size() - 1));
    reject(stereo + "x");
    reject(riff("tail"));
    reject(riff("JUNK" + little(4, {UINT32_MAX})));
    reject(riff(chunk("data", pcm8)));
    reject(riff(chunk("fmt ", format(8))));
    reject(riff(chunk("fmt ", format(8)) + chunk("data", pcm8) + chunk("data", pcm8)));
    reject(riff(chunk("fmt ", format(8)) + chunk("data", pcm8) + "JUNK" + little(4, {4}) + "x"));
    reject(riff(chunk("fmt ", format(8)) + chunk("fmt ", format(8)) + chunk("data", pcm8)));
    reject(wave(format(8) + "x", pcm8));
    reject(wave(format(8), ""));
    reject(wave(format(16, 2), pcm8));
    reject(wave(format(8, 0), pcm8));
    reject(wave(format(8, 1, 1, 0), pcm8));
    reject(wave(format(8, 1, 7), pcm8));
    reject(wave(format(32, 1, 1, 0x80000000), little(4, {0})));
    reject(wave(format(32, 1, 3), little(4, {0x7fc00000})));
    reject(wave(format(32, 1, 3), little(4, {0x7f800000})));
    reject(wave(extended, little(4, {1, 0})));
    reject(wave(pcm20, little(4, {0x100, 0})));
    extendedFloat[18] = 24;
    reject(wave(extendedFloat, floats));
    for (auto index : {8u, 12u, 16u, 20u, 26u, 39u}) {
        auto corrupt = extended;
        corrupt[index] ^= 1;
        reject(wave(corrupt, little(4, {0, 0})));
    }

    auto clip = MUST(runtime.resources().load<AudioClip>("stereo.wav"));
    MUST(runtime.unloadModule("AlphaAudio"));
    CHECK(clip->frames() == 3 && clip->samples[3] == -0.5f);
    CHECK_ERROR(runtime.resources().load<AudioClip>("stereo.wav"));
    MUST(runtime.loadModule(argv[2]));
#if ALPHA_DOCUMENT_FORMATS && defined(ALPHA_TEST_PLAYBACK)
    CHECK(volume() == 0.75);
#endif
    auto fresh = MUST(runtime.resources().load<AudioClip>("stereo.wav"));
    CHECK(std::ranges::equal(clip->samples, fresh->samples));
}
