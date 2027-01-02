#include <Alpha/Engine/AudioMixer.hpp>
#include <Alpha/Engine/AudioTransition.hpp>

using namespace Alpha::Engine::MegaDrive;

namespace {
static_assert([] {
    AudioMixer a, b;
    a.listener.x = 42;
    b.buses[0].gain = 128;
    b.buses[0].solo = true;
    Alpha::Engine::AudioTransition<AudioMixer> transition;
    if (!transition.start(a, b, 10)) return false;
    transition.advance(a, 5);
    if (a.buses[0].gain != 192 || a.buses[1].gain != 128) return false;
    transition.advance(a, 5);
    return a.buses[0].solo && a.listener.x == 42 && !transition.active();
}());
[[noreturn]] void fail() {
    color(0, 0x00e);
    while (true) vblank();
}

void check(bool condition) { if (!condition) fail(); }

// Symmetric triangle. Its period is exactly 16 PCM samples.
struct Wave {
    Byte data[1600]{};
    constexpr Wave() {
        for (unsigned i = 0; i < sizeof data; ++i) {
            const unsigned phase = i & 15;
            data[i] = Byte(32 + (phase < 8 ? phase : 16 - phase) * 24);
        }
    }
};
constexpr Wave wav;

struct Encoded {
    Byte data[112 * 16]{};
    constexpr Encoded() {
        // Consecutive nibble pairs encode equal samples. At half rate this
        // produces another 16-sample triangle, now from SPU data.
        for (unsigned i = 0; i < 112 * 14; ++i) {
            const unsigned p = i & 15;
            const int level = 3 * int(p < 8 ? p : 16 - p) / 2 - 6;
            data[(i / 14) * 16 + 2 + (i % 14)] = Byte((level & 15) * 17);
        }
        data[111 * 16 + 1] = 1;
    }
};
constexpr Encoded encoded;

void mixerChecks(GameAudio& audio) {
    AudioMixer mixer;
    Byte preset[AudioMixer::bytes]{'A', 'M', 'X', 1};
    for (unsigned i = 4; i < sizeof preset; i += 12) {
        // Unity gain and pitch, center pan.
        preset[i] = preset[i + 2] = preset[i + 4] = 0xe8;
        preset[i + 1] = preset[i + 3] = preset[i + 5] = 3;
    }
    preset[4] = 0xf4;
    preset[5] = 1;
    check(mixer.load(preset, sizeof preset) && mixer.master.gain == 128);
    preset[4] = 0;
    preset[62] = 4;
    check(!mixer.load(preset, sizeof preset) && mixer.master.gain == 128);
    preset[62] = 0;
    preset[10] = 1;
    check(!mixer.load(preset, sizeof preset) && !mixer.load(nullptr, sizeof preset));
    AudioSource source{Dialogue, 15, {0, 0, 60}, 10, 110};
    const auto center = mixer.route(source);
    check(center.volume == 4 && center.pan == Pan::Center);
    mixer.buses[Music].solo = true;
    check(!mixer.route(source).volume);
    mixer.buses[Dialogue].solo = true;
    check(mixer.route(source).volume == 4);
    mixer.buses[Dialogue].mute = true;
    check(!mixer.route(source).volume);
    mixer.buses[Dialogue].mute = false;
    mixer.listener = {-32768, -32768, -32768};
    source.position = {32767, 32767, 32767};
    source.farDistance = 65535;
    check(!mixer.route(source).volume);
    source.farDistance = 5;
    check(!mixer.start(audio, Sound::fm(900, 10), source));
    const auto voice = mixer.start(audio, Sound::noise(Noise::WhiteLow, 0));
    check(voice && audio.play(Sound::noise(Noise::WhiteMedium, 1)));
    mixer.update(audio);
    check(!mixer.set(voice, {}));
    audio.stopAll();
}

void silentChecks(GameAudio& device) {
    GameAudio audio;
    check(!audio.open() && audio.open(true));
    check(!audio.open(true));
    mixerChecks(audio);
    check(!audio.start(Sound::tone(0, 200, 1)) && !audio.start(Sound::fm(40, 4, 0)));
    check(!audio.start(Sound::noise(Noise(7), 0)) && !audio.start(Sound::tone(200, 200, 0), 16));
    Byte malformed[64]{};
    check(!audio.uploadSound(malformed, sizeof malformed)); // missing end
    malformed[1] = 3;
    check(!audio.uploadSound(malformed, sizeof malformed)); // looping
    malformed[1] = 1;
    malformed[0] = 0x50;
    check(!audio.uploadSound(malformed, sizeof malformed)); // predictor
    malformed[0] = 0x0d;
    check(!audio.uploadSound(malformed, sizeof malformed)); // shift
    malformed[0] = 0;
    check(!audio.uploadSound(malformed, 63) && !audio.uploadSound(malformed, 64, 2000));
    const auto imported = audio.uploadSound(malformed, 64, 44100);
    check(imported && audio.play(imported));
    audio.stopAll();
    auto sample = audio.uploadPcm(wav.data, sizeof wav.data);
    check(sample && !device.start(sample) && !audio.start(sample, 0));
    auto a = audio.start(Sound::tone(400, 600, 0));
    const auto b = audio.start(Sound::tone(500, 500, 1));
    const auto c = audio.start(Sound::tone(600, 600, 2));
    const auto d = audio.start(Sound::tone(700, 700, 3));
    check(!audio.owns(a) && !audio.mix(a, 12) && !audio.pan(b, Pan::Left));
    audio.stop(a);
    check(!a && audio.owns(b) && audio.owns(c) && audio.owns(d));
    audio.update();
    check(!audio.owns(b) && audio.owns(c));
    audio.update();
    check(!audio.owns(c) && audio.owns(d));
    const auto pcm = audio.start(sample, 8000);
    for (unsigned i = 0; i < 11; ++i) audio.update();
    check(audio.owns(pcm) && !audio.owns(d));
    audio.update();
    check(!audio.owns(pcm));
    check(!audio.uploadPcm(nullptr, 16) && !audio.uploadPcm(wav.data, GameAudio::sampleCapacity));
    const auto loop = audio.start(Sound::noise(Noise::WhiteLow, 0));
    audio.close();
    check(!audio.owns(loop) && audio.open(true) && !audio.start(sample));
}
}

extern "C" void alphaMain() {
    initialize();
    display(true);
    GameAudio audio;
    check(audio.open());
    silentChecks(audio);
    const auto sample = audio.uploadPcm(wav.data, sizeof wav.data, 12);
    const auto imported = audio.uploadSound(encoded.data, sizeof encoded.data);
    check(sample && imported);
    AudioVoice voice, fm[6];
    AudioMixer mixer;
    for (unsigned frame = 0;; ++frame) {
        vblank();
        audio.update();
        switch (frame) {
        case 6:
            voice = audio.start(Sound::tone(850, 850, 12), 10);
            break;
        case 18:
            check(!audio.owns(voice));
            break;
        case 22:
            voice = audio.start(Sound::noise(Noise::WhiteLow, 0), 13);
            break;
        case 34:
            check(audio.owns(voice));
            audio.stop(voice);
            break;
        case 38:
            for (auto& ch : fm) ch = audio.start(Sound::fm(350, 0, 2, 0, Pan::Left), 0);
            check(audio.mix(fm[0], 15));
            break;
        case 48:
            check(audio.mix(fm[0], 0) && audio.pan(fm[5], Pan::Right) && audio.mix(fm[5], 15));
            break;
        case 58:
            voice = audio.start(imported, 16000, Pan::Center);
            check(voice && !audio.owns(fm[5]) && !audio.mix(voice, 7) && !audio.uploadPcm(wav.data, 2));
            check(audio.play(Sound::fm(240, 2), 0) && audio.owns(voice));
            break;
        case 67:
            check(audio.owns(voice));
            break;
        case 75:
            check(!audio.owns(voice));
            audio.stopAll();
            break;
        case 78:
            voice = audio.start(sample, 4000);
            check(bool(voice));
            break;
        case 82:
            check(audio.owns(voice) && audio.play(sample, 16000, Pan::Right) && !audio.owns(voice));
            break;
        case 92:
            voice = mixer.start(audio, sample, {Effects, 15, {-20, 0, 0}, 25, 125});
            check(bool(voice));
            break;
        case 96:
            check(mixer.set(voice, {Effects, 15, {75, 0, 0}, 25, 125}));
            break;
        case 100:
            mixer.buses[Music].solo = true;
            break;
        case 106:
            check(!audio.owns(voice));
            voice = mixer.start(audio, Sound::fm(430, 0, 2, 0), {Music, 15, {20, 0, 0}, 25, 125});
            check(bool(voice));
            break;
        case 112:
            mixer.listener.x = 40;
            mixer.master.gain = 128;
            break;
        case 118:
            mixer.master.mute = true;
            break;
        case 124:
            audio.stopAll();
            voice = audio.start(sample);
            check(bool(voice));
            audio.close();
            check(audio.open(true) && !audio.owns(voice) && !audio.start(sample));
            voice = audio.start(Sound::noise(Noise::WhiteHigh, 0));
            break;
        case 130:
            check(audio.owns(voice));
            audio.close();
            check(audio.open() && !audio.start(sample) && !audio.owns(voice));
            voice = audio.start(Sound::tone(600, 600, 1));
            break;
        case 131:
            check(!audio.owns(voice));
            audio.close();
            color(0, 0x0e0);
            break;
        }
        mixer.update(audio);
    }
}
