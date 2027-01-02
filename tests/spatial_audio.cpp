#include "Check.hpp"
#include <Alpha/Engine/Authoring/AudioMixerDocument.hpp>
#include <Alpha/Engine/SpatialAudio.hpp>
#include <Alpha/Engine/AudioTransition.hpp>
#include <Alpha/Engine/SceneStorage.hpp>
#include <Alpha/Engine/Runtime.hpp>
#include <fstream>
#include <filesystem>

using namespace Alpha::Engine;
using namespace Alpha::Engine::Authoring;
namespace {
struct Object {
    Transform pose;
    const Transform& transform() const { return pose; }
};
struct Example {
    using Storage = Levels::SceneStorage;
    unsigned revision() const { return scene; }
    unsigned scene{1};
    AudioSource source{.clip = "audio/bell.adpcm"};
    AudioWall wall{};
    AudioListener listener{};
    Object player{{{2, 0, 0}}}, barrier{{{1, 0, 0}}}, ears;
    template<class T> Status each(auto&, auto&& visit) {
        if constexpr (std::is_same_v<T, AudioSource>) return visit(0, player, source);
        if constexpr (std::is_same_v<T, AudioWall>) return visit(1, barrier, wall);
        if constexpr (std::is_same_v<T, AudioListener>) return visit(2, ears, listener);
    }
};
void spatialMixing() {
    AudioSource src;
    AudioMixer mixer;
    AudioMixer current, target;
    target.buses[1] = {.gain=.5f, .pitch=2, .pan=-1, .echo=.8f, .delay=.3f, .solo=true};
    AudioTransition<AudioMixer> fade;
    CHECK(fade.start(current, target, 20));
    fade.advance(current, 10);
    CHECK(fade.active() && current.valid());
    CHECK(current.route(0).gain == .5f && current.route(1).gain == .75f);
    CHECK(current.route(1).pitch == 1.5f && current.route(1).pan == -.5f);
    CHECK(current.route(1).echo == .4f && std::abs(current.route(1).delay - .21f) < .0001f);
    CHECK(!fade.start(current, target, 65536));
    fade.advance(current, ~0u);
    CHECK(!fade.active() && current.buses[1].solo && current.route(0).mute);
    CHECK(fade.start(current, mixer, 20));
    fade.advance(current, 10);
    CHECK(current.route(0).gain == .5f && !current.route(0).mute);
    CHECK(fade.start(current, target, 0));
    CHECK(!fade.active() && current.buses[1].solo);
    target.master.gain = -1;
    CHECK(!fade.start(current, target, 1));
    auto dry = mixer.route(0);
    auto mix = [&](acoustics::Path path) { return path.mix(dry, 22050, 1); };
    auto closeMix = mix({{}, {1, 0, 0}, src});
    auto distantMix = mix({{}, {3, 0, 0}, src});
    CHECK(closeMix.dry.left == 0 && closeMix.dry.right > distantMix.dry.right && distantMix.dry.right > 0);
    CHECK(!mix({{}, {31, 0, 0}, src}).dry.audible());
    acoustics::Path path({}, {3, 0, 0}, src);
    path.wall({AudioWall{.transmission = .25f}, Transform{{1, 0, 0}}});
    CHECK(std::abs(int(mix(path).dry.right) * 4 - int(distantMix.dry.right)) < 4);
    acoustics::Path mirror({}, {0, 0, 1}, src);
    mirror.wall({AudioWall{.width = .1f, .depth = 3, .reflection = .8f}, Transform{{-1, 0, 0}}});
    auto wet = mix(mirror);
    CHECK(wet.wet.left > wet.wet.right && wet.delay > 0 && wet.dry.left == wet.dry.right);
    acoustics::Path miss({}, {0, 0, 1}, src);
    miss.wall({AudioWall{}, Transform{{-2, 0, -5}}});
    CHECK(!mix(miss).wet.audible());
    src.spatialBlend = 0;
    CHECK(mix({{}, {40, 0, 0}, src}).dry.left == mix({{}, {1, 0, 0}, src}).dry.right);
    src.clip[0] = '/';
    CHECK(!src.valid());
    mixer.buses[3].solo = true;
    mixer.buses[3].pitch = 1.3f;
    CHECK(mixer.route(0).mute && !mixer.route(3).mute);
    mixer.master.mute = true;
    CHECK(!path.mix(mixer.route(3), 22050, 1).dry.audible());
    auto doc = MUST(AudioMixerDocument::encode(mixer));
    auto restored = MUST(AudioMixerDocument::decode(doc));
    auto blob = MUST(restored.encode());
    auto settings = MUST(AudioMixer::decode(blob.data, sizeof(blob)));
    CHECK(settings.master.mute && settings.buses[3].solo && std::abs(settings.buses[3].pitch - 1.3f) < .001f);
    blob.data[0] = 0;
    CHECK(!AudioMixer::decode(blob.data, sizeof(blob)) && !AudioMixerDocument::decode("{}"));
}
void scene() {
    std::string wav("RIFF\x28\0\0\0WAVEfmt \x10\0\0\0\x01\0\x01\0\x22\x56\0\0\x44\xac\0\0\x02\0\x10\0"
                    "data\x04\0\0\0\x00\x64\x00\x9c",
                    48);
    auto clip = MUST(AudioClipImport::wave(wav));
    CHECK(clip.rate == 22050 && clip.adpcm.size() == 64 && clip.adpcm[1] == 1);
    wav.pop_back();
    CHECK(!AudioClipImport::wave(wav));
    namespace fs = std::filesystem;
    auto root = fs::current_path() / "spatial-audio-fixture";
    fs::create_directories(root / "audio");
    std::ofstream(root / "audio/bell.adpcm", std::ios::binary).write(clip.adpcm.data(), clip.adpcm.size());
    auto settings = MUST((AudioMixer{}.encode()));
    std::ofstream(root / "audio/main.mix", std::ios::binary)
        .write(reinterpret_cast<char*>(settings.data), sizeof(settings));
    {
        auto runtime = MUST(Runtime::create({.workers = 1, .assetRoot = root, .headless = true}));
        auto& device = runtime.audio();
        auto sound = MUST(device.uploadSound(clip.adpcm.data(), unsigned(clip.adpcm.size())));
        auto voice = MUST(device.start(sound, 22050, 500, 0));
        CHECK(device.mix(voice, 0, 300) && !device.mix(voice, 0x4000, 0));
        for (int i = 0; i < 24; ++i)
            MUST(device.play(sound, 22050));
        CHECK(!device.owns(voice) && !device.mix(voice, 100, 200));
        Example scenes;
        SpatialAudio<Example, true> system;
        MUST(system.update(runtime, scenes, .01f));
        scenes.source.loop = true;
        for (int i = 0; i < 40; ++i)
            MUST(system.update(runtime, scenes, .016f));
        ++scenes.scene;
        fs::remove(root / "audio/bell.adpcm");
        MUST(system.update(runtime, scenes, .01f));
        scenes.source.playing = false;
        MUST(system.update(runtime, scenes, .01f));
        scenes.source.playing = true;
        scenes.source.group = 7;
        CHECK(!system.update(runtime, scenes, .01f));
    }
    fs::remove_all(root);
}
} // namespace
int main() {
    spatialMixing();
    scene();
}
