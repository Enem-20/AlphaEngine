#pragma once
#include <string_view>

namespace Alpha::Engine {
struct AudioGroups {
    static constexpr const char* labels[]{"Master", "Effects", "Music", "Dialogue", "Ambience"};
    static constexpr unsigned count = sizeof(labels) / sizeof(*labels) - 1;
};

// Group indices refer to the same mixer buses on every backend.
struct AudioSource {
    static constexpr auto type = "Alpha.AudioSource.v1";
    char clip[96]{};
    unsigned rate{22050}, group{};
    float volume{1}, pitch{1}, nearDistance{1}, farDistance{30}, spatialBlend{1};
    bool playing{true}, loop{};
    unsigned trigger{}; // Increment to retrigger a one-shot without toggling the component.
    static constexpr void editorChoices(auto choice) {
        for (unsigned i = 0; i < AudioGroups::count; ++i)
            choice("group", i, AudioGroups::labels[i + 1]);
    }
    bool valid() const {
        unsigned n = 0;
        while (n < sizeof(clip) && clip[n])
            ++n;
        const std::string_view key(clip, n);
        return n < sizeof(clip) &&
               (key.empty() || (key.ends_with(".adpcm") && key.front() != '/' && key.find("..") == key.npos &&
                                key.find_first_of(":\\") == key.npos)) &&
               rate >= 44 && rate <= 176399 && group < AudioGroups::count && volume >= 0 && volume <= 2 &&
               pitch >= .25f && pitch <= 4 && nearDistance > 0 && farDistance > nearDistance && farDistance <= 100000 &&
               spatialBlend >= 0 && spatialBlend <= 1;
    }
};
struct AudioListener {
    static constexpr auto type = "Alpha.AudioListener.v1";
    float gain{1};
    int priority{};
    bool enabled{true};
    bool valid() const { return gain >= 0 && gain <= 2; }
};
struct AudioWall {
    static constexpr auto type = "Alpha.AudioWall.v1";
    float width{1}, height{3}, depth{.15f};
    float transmission{.25f}, reflection{.35f};
    bool enabled{true};
    bool valid() const {
        return width > 0 && width <= 100000 && height > 0 && height <= 100000 && depth > 0 && depth <= 100000 &&
               transmission >= 0 && transmission <= 1 && reflection >= 0 && reflection <= 1;
    }
};

inline void audioFields(AudioSource& a, auto&& visit) {
    visit("clip", a.clip);
    visit("rate", a.rate);
    visit("group", a.group);
    visit("volume", a.volume);
    visit("pitch", a.pitch);
    visit("nearDistance", a.nearDistance);
    visit("farDistance", a.farDistance);
    visit("spatialBlend", a.spatialBlend);
    visit("playing", a.playing);
    visit("loop", a.loop);
    visit("trigger", a.trigger);
}
inline void audioFields(AudioListener& a, auto&& visit) {
    visit("gain", a.gain);
    visit("priority", a.priority);
    visit("enabled", a.enabled);
}
inline void audioFields(AudioWall& a, auto&& visit) {
    visit("width", a.width);
    visit("height", a.height);
    visit("depth", a.depth);
    visit("transmission", a.transmission);
    visit("reflection", a.reflection);
    visit("enabled", a.enabled);
}
} // namespace Alpha::Engine
