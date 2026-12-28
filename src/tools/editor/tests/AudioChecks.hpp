#pragma once
#include "AudioAssets.hpp"

namespace Editor {
inline Alpha::Engine::Status checkAudioAssets(const std::filesystem::path& root) {
    using namespace Alpha::Engine;
    namespace fs = std::filesystem;
    std::error_code ec;
    fs::create_directories(root, ec);
    if (ec) return fail("Cannot prepare audio project");
    StudioFiles files;
    AudioAssets assets;
    AudioMixer mixer;
    auto base = fs::canonical(root, ec);
    if (auto s = assets.open(base, {}, &files, mixer); !s) return s;
    mixer.buses[2].gain = .4f;
    if (auto s = assets.save(mixer); !s) return s;
    auto preview = assets.load({});
    if (!preview || !assets.create({}, *preview) || assets.create({}, *preview))
        return fail("Cannot safely import a test impulse");
    AudioAssets reopened;
    AudioMixer copy;
    if (auto s = reopened.open(base, base / Authoring::AudioMixerDocument::source, &files, copy); !s) return s;
    if (copy.buses[2].gain != mixer.buses[2].gain) return fail("Mixer settings not preserved");
    const auto packed = base / Authoring::AudioMixerDocument::output;
    auto source = readDocumentFile(base / Authoring::AudioMixerDocument::source);
    copy.master.mute = true;
    if (!writeDocumentFile(packed, "external") || reopened.save(copy) ||
        readDocumentFile(packed).value_or("") != "external" ||
        readDocumentFile(base / Authoring::AudioMixerDocument::source) != source)
        return fail("External mixer edit clobbered or incomplete transaction");
    return {};
}
} // namespace Editor
