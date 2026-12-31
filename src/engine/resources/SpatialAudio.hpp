#pragma once

#include <Alpha/Engine/AudioMixer.hpp>
#include <Alpha/Engine/SceneSelection.hpp>
#if ALPHA_PS1
#include <Alpha/Engine/GameAssets.hpp>
#include <Alpha/Engine/detail/GameArenas.hpp>
#elif !ALPHA_PACKED_GAME
#include <cstring>
#include <filesystem>
#include <Alpha/Contracts/IO.hpp>
#endif

namespace Alpha::Engine {
namespace acoustics {
// Gameplay scenes cache the ECS membership mask. Small standalone hosts
// can supply the same visitor API without owning an ECS.
template<class Scenes, class Component, class = void> struct Selection {
    Status each(Scenes& scenes, auto& runtime, auto&& visit) { return scenes.template each<Component>(runtime, visit); }
};

template<class Scenes, class Component>
struct Selection<Scenes, Component, std::void_t<typename Scenes::template Selection<ComponentMatch::All, Component>>> {
    typename Scenes::template Selection<ComponentMatch::All, Component> objects;
    Status each(Scenes& scenes, auto& runtime, auto&& visit) {
        return objects.each(scenes, runtime, [&](unsigned index, auto& owner) {
            return visit(index, owner, *owner.template getComponent<Component>());
        });
    }
};

struct Library {
    template<class T> static Result<T> read(auto& resources, const char* key, unsigned limit, auto&& decode) {
#if ALPHA_PS1
        (void)resources;
        GameAssets pack;
        if (auto s = pack.open(); !s) return fail(s.error());
        auto stream = pack.stream(key);
        if (!stream) return fail(stream.error());
        const auto size = stream->size();
        if (!size || size > limit) return fail("Audio asset size outside budget");
        struct Buffer {
            void* data;
            ~Buffer() { detail::resourceArena().release(data); }
        } buffer{detail::resourceArena().allocate(size)};
        if (!buffer.data) return fail("Audio asset exceeds resource arena");
        auto bytes = stream->read(buffer.data, size);
        if (!bytes) return fail(bytes.error());
        return decode(static_cast<const unsigned char*>(buffer.data), *bytes);
#elif ALPHA_PACKED_GAME
        auto file = resources.readResource(key);
        if (!file) return fail(file.error());
        if (file->bytes.empty() || file->bytes.size() > limit) return fail("Audio asset size outside budget");
        return decode(reinterpret_cast<const unsigned char*>(file->bytes.data()), unsigned(file->bytes.size()));
#else
        // Match the world reader's asset boundary even in games that omit the
        // optional desktop resource-provider module.
        auto root = resources.access(".", [](const auto& lease, const char*) {
            using Backend = typename std::remove_reference_t<decltype(resources)>::Backend;
            return Backend::localRoot(lease);
        });
        if (!root) return fail(root.error());
        namespace fs = std::filesystem;
        std::error_code ec;
        auto utf8 = [](std::string_view name) {
            std::u8string out(name.size(), char8_t{});
            std::memcpy(out.data(), name.data(), name.size());
            return fs::path(out);
        };
        auto base = fs::canonical(utf8(*root), ec);
        if (ec) return fail("Missing audio root");
        auto path = fs::canonical(base / utf8(key), ec);
        if (ec || !fs::is_regular_file(path, ec)) return fail("Missing audio asset");
        auto relative = path.lexically_relative(base);
        if (relative.empty() || *relative.begin() == "..") return fail("Audio asset outside root");
        auto count = fs::file_size(path, ec);
        if (ec || !count || count > limit) return fail("Audio asset exceeds size limit");
        std::string bytes(count, '\0');
        if (!Alpha::IO::InputFile(path, Alpha::IO::binary).read(bytes.data(), count)) return fail("Cannot read audio file");
        return decode(reinterpret_cast<const unsigned char*>(bytes.data()), unsigned(count));
#endif
    }
    static Result<Sound> clip(auto& runtime, const char* key) {
        auto resources = runtime.resources();
        // The cache holds a tiny handle, never a duplicate PCM buffer or ADPCM stream.
        char name[104] = "spu/";
        for (unsigned i = 0; key[i]; ++i) {
            if (i >= 95) return fail("Audio path too long");
            name[4 + i] = key[i];
        }
        if (auto handle = resources.template handle<Sound>(name))
            if (auto* found = resources.get(*handle)) return *found;
        return read<Sound>(resources, key, 0x80000 - 0x1040,
                           [&](const unsigned char* bytes, unsigned count) -> Result<Sound> {
                               auto sound = runtime.audio().uploadSound(bytes, count);
                               if (!sound) return fail(sound.error());
                               auto saved = resources.template add<Sound>(name, *sound);
                               if (!saved) return fail(saved.error());
                               return *sound;
                           });
    }
};
struct Channel {
    unsigned index{};
    bool active{};
    std::uint64_t key{};
    unsigned trigger{};
    Sound sound;
    Playback playback;

    Status play(auto& runtime, const AudioSource& src, const Mix& mix, float dt) {
        std::uint64_t hash = 14695981039346656037ull;
        for (auto p = src.clip; *p; ++p)
            hash = (hash ^ static_cast<unsigned char>(*p)) * 1099511628211ull;
        if (!sound || key != hash || trigger != src.trigger) {
            if (!sound || key != hash) {
                auto file = Library::clip(runtime, src.clip);
                if (!file) return fail(file.error());
                sound = *file;
                key = hash;
            }
            playback.stop(runtime.audio());
            trigger = src.trigger;
        }
        active = true;
        return playback.tick(runtime.audio(), sound, mix, dt, src.loop);
    }
};
} // namespace acoustics

// Instantiate only for scenes using audio. Fixed platforms allocate channel and
// wall slots from the exact component capacities generated by the scene tool.
template<class Scenes, bool WithMixer = false> class SpatialAudio {
    using Storage = typename Scenes::Storage;
    typename Storage::template Indexed<acoustics::Channel, "AudioSource"> channels_;
    typename Storage::template List<acoustics::Wall, "AudioWall"> walls_;
    acoustics::Selection<Scenes, AudioSource> sources_;
    acoustics::Selection<Scenes, AudioListener> listeners_;
    acoustics::Selection<Scenes, AudioWall> barriers_;
    GameAudio::Lease lease_;
    unsigned scene_{};

    void reset() {
        channels_.eraseIf([&](auto& ch) {
            if (auto* device = lease_.get()) ch.playback.stop(*device);
            return true;
        });
        lease_.reset();
    }
    Status prepare(auto& runtime, Scenes& scenes, acoustics::Listener& listener) {
        if (scene_ != scenes.revision() || lease_.get() != &runtime.audio()) {
            reset();
            if constexpr (WithMixer) {
                auto resources = runtime.resources();
                auto file = acoustics::Library::read<AudioMixer>(resources, "audio/main.mix", AudioMixer::bytes,
                                                                 AudioMixer::decode);
                if (!file) return fail(file.error());
                mixer = *file;
            }
            lease_.reset(&runtime.audio());
            scene_ = scenes.revision();
        }
        if (!mixer.valid()) return fail("Invalid audio mixer");
        bool found = false;
        int priority = 0;
        if (auto s = listeners_.each(scenes, runtime,
                                     [&](unsigned, auto& obj, const AudioListener& item) -> Status {
                                         if (!item.enabled || (found && item.priority <= priority)) return {};
                                         if (!item.valid()) return fail("Invalid AudioListener");
                                         const auto& pose = obj.transform();
                                         listener = {pose.position, acoustics::Basis(pose.rotation).axis[0], item.gain};
                                         found = true;
                                         priority = item.priority;
                                         return {};
                                     });
            !s)
            return s;
        walls_.clear();
        if (auto s = barriers_.each(scenes, runtime,
                                    [&](unsigned, auto& obj, const AudioWall& wall) -> Status {
                                        if (!wall.enabled) return {};
                                        if (!wall.valid() || walls_.size() >= walls_.max_size())
                                            return fail("Invalid AudioWall or wall capacity");
                                        walls_.emplace_back(wall, obj.transform());
                                        return {};
                                    });
            !s)
            return s;
        return {};
    }

  public:
    AudioMixer mixer;
    ~SpatialAudio() { reset(); }

    [[nodiscard]] Status update(auto& runtime, Scenes& scenes, float dt) {
        if (!(dt >= 0 && dt < 3600)) return fail("Invalid audio time step");
        for (auto& ch : channels_)
            ch.active = false;
        acoustics::Listener listener;
        bool prepared = false;
        auto result = sources_.each(scenes, runtime, [&](unsigned index, auto& obj, const AudioSource& src) -> Status {
            if (!src.playing || !src.clip[0]) return {};
            if (!src.valid()) return fail("Invalid AudioSource");
            if (!prepared) {
                if (auto status = prepare(runtime, scenes, listener); !status) return status;
                prepared = true;
            }
            auto* ch = channels_.find(index);
            if (!ch) {
                acoustics::Channel channel{};
                channel.index = index;
                if (!channels_.append(channel)) return fail("AudioSource capacity");
                ch = &channels_.back();
            }
            acoustics::Path path(listener, obj.transform().position, src);
            if (src.spatialBlend > 0)
                for (const auto& wall : walls_)
                    path.wall(wall);
            return ch->play(runtime, src, path.mix(mixer.route(src.group), src.rate, src.pitch), dt);
        });
        channels_.eraseIf([&](auto& ch) {
            if (!ch.active)
                if (auto* device = lease_.get()) ch.playback.stop(*device);
            return !ch.active;
        });
        return result;
    }
};
} // namespace Alpha::Engine
