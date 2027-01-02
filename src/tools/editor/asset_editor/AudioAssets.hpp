#pragma once
#include <Alpha/Engine/Authoring/AudioMixerDocument.hpp>
#include "StudioFiles.hpp"
#include <cmath>

namespace Editor {
class AudioAssets {
    using Path = std::filesystem::path;
    using Document = Alpha::Engine::Authoring::AudioMixerDocument;
    using Clip = Alpha::Engine::Authoring::AudioClipImport;
    using Mixer = Alpha::Engine::AudioMixer;
    using Status = Alpha::Engine::Status;
    using Change = ProjectChange;
    Path root_;
    StudioFiles* files_{};
    std::vector<Change> pair_;

    Status directories() const {
        auto folder = root_;
        for (auto part : {"assets", "audio"}) {
            folder /= part;
            std::error_code ec;
            std::filesystem::create_directory(folder, ec);
            if (ec || std::filesystem::canonical(folder, ec) != folder || ec)
                return Alpha::Engine::fail("Cannot use assets/audio");
        }
        return {};
    }

  public:
    Path editPath() const {
        for (const auto& file : pair_)
            if (file.kind == Change::Kind::Edit) return file.path;
        return {};
    }
    Status open(Path project, const Path& file, StudioFiles* files, Mixer& mixer) {
        using namespace Alpha::Engine;
        namespace fs = std::filesystem;
        root_ = std::move(project);
        files_ = files;
        const bool alternate = file == root_ / Document::alternate;
        if (!file.empty() && file != root_ / Document::source && !alternate)
            return fail("Open main.mixer.json or alternate.mixer.json under assets/audio");
        pair_.clear();
        for (auto name : {alternate ? Document::alternate : Document::source,
                          alternate ? Document::alternateOutput : Document::output}) {
            auto& change = pair_.emplace_back();
            change.path = root_ / name;
            std::error_code ec;
            if (fs::symlink_status(change.path, ec).type() == fs::file_type::not_found) {
                change.kind = Change::Kind::Create;
                continue;
            }
            if (!ProjectChanges::inside(root_, change.path) || fs::file_size(change.path, ec) > 65536)
                return fail("Unsafe or oversized mixer asset");
            if (auto s = files_->check(change.path); !s) return s;
            auto bytes = StudioFiles::resolve(files_).read(change.path);
            if (!bytes) return fail(bytes.error());
            if (bytes->size() > 65536) return fail("Oversized mixer asset");
            change.before = std::move(*bytes);
        }
        if (pair_[0].kind == Change::Kind::Edit) {
            auto decoded = Document::decode(pair_[0].before);
            if (!decoded) return fail(decoded.error());
            mixer = *decoded;
        } else if (pair_[1].kind == Change::Kind::Edit) {
            const auto& binary = pair_[1].before;
            auto decoded =
                Mixer::decode(reinterpret_cast<const unsigned char*>(binary.data()), unsigned(binary.size()));
            if (!decoded) return fail(decoded.error());
            mixer = *decoded;
        }
        return {};
    }
    Status save(const Mixer& mixer) {
        auto source = Document::encode(mixer);
        auto packed = mixer.encode();
        if (!source || !packed) return Alpha::Engine::fail("Invalid mixer");
        if (auto status = directories(); !status) return status;
        pair_[0].after = std::move(*source);
        pair_[1].after.assign(reinterpret_cast<const char*>(packed->data), sizeof(*packed));
        if (auto status = files_->commit(root_, pair_); !status) return status;
        for (auto& change : pair_) {
            change.before = std::move(change.after);
            change.kind = Change::Kind::Edit;
        }
        return {};
    }
    std::vector<Path> sources() const {
        namespace fs = std::filesystem;
        std::vector<Path> result{Path{}};
        std::error_code ec;
        const auto folder = root_ / "imports/audio";
        if (fs::canonical(folder, ec) != folder || ec) return result;
        for (fs::directory_iterator it(folder, ec), end; !ec && it != end; it.increment(ec)) {
            const auto& path = it->path();
            if ((path.extension() == ".wav" || path.extension() == ".WAV") && ProjectChanges::inside(root_, path))
                result.push_back(path);
        }
        std::sort(result.begin() + 1, result.end());
        return result;
    }
    static std::string name(const Path& file) {
        auto stem = file.stem().u8string();
        return file.empty() ? "audio/Knock.adpcm" : "audio/" + std::string(stem.begin(), stem.end()) + ".adpcm";
    }
    Alpha::Engine::Result<Clip> load(const Path& file) const {
        using namespace Alpha::Engine;
        if (file.empty()) {
            // A short decaying noise impulse for testing pan, blocking and delayed reflections.
            Clip impulse{22050, std::string(1024, '\0')};
            unsigned state = 77;
            for (unsigned block = 0; block < 64; ++block) {
                impulse.adpcm[16 * block] = char(1 + block / 7);
                for (unsigned j = 2; j < 16; ++j) {
                    state = 1664525 * state + 1013904223;
                    impulse.adpcm[16 * block + j] = char(state >> 24);
                }
            }
            impulse.adpcm[16 * 63 + 1] = 1;
            return impulse;
        }
        std::error_code ec;
        if (!ProjectChanges::inside(root_, file) || std::filesystem::file_size(file, ec) > 4 * 1024 * 1024)
            return fail("Choose a WAV up to 4 MiB under imports/audio");
        auto bytes = StudioFiles::resolve(files_).read(file);
        if (!bytes) return fail(bytes.error());
        if (bytes->size() > 4 * 1024 * 1024) return fail("Choose a WAV up to 4 MiB under imports/audio");
        return Clip::wave(*bytes);
    }
    Status create(const Path& file, const Clip& clip) {
        auto key = name(file);
        if (key.size() >= 96 || key.find("..") != key.npos || key.find_first_of(":\\") != key.npos)
            return Alpha::Engine::fail("Choose a shorter clip name without special characters");
        if (auto status = directories(); !status) return status;
        Change change;
        change.path = root_ / "assets" / std::u8string(key.begin(), key.end());
        change.kind = Change::Kind::Create;
        change.after = clip.adpcm;
        std::error_code ec;
        if (std::filesystem::exists(change.path, ec))
            return Alpha::Engine::fail("Clip already exists. Rename the WAV first.");
        return files_->commit(root_, {change});
    }
};
} // namespace Editor
