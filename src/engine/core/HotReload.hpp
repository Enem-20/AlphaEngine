#pragma once

#include <Alpha/Contracts/Result.hpp>
#include <algorithm>
#include <map>
#include <string_view>

namespace Alpha::Engine {

struct HotReloadSettings {
    static constexpr auto settingsKey = "hotReload";
    using Rules = std::map<std::string, bool, std::less<>>;

    bool enabled = true;
    bool modules = true;
    bool resources = true;
    bool settings = true;
    Rules groups, systems, assets, files;

    bool operator==(const HotReloadSettings&) const = default;

    [[nodiscard]] bool moduleEnabled(std::string_view module) const noexcept {
        return enabled && modules && systemEnabled(module);
    }

    [[nodiscard]] bool resourceEnabled(std::string_view relativePath) const noexcept {
        if (!enabled || !resources) return false;
        if (auto it = files.find(relativePath); it != files.end()) return it->second;
        if (assets.empty() && systems.empty() && groups.empty()) return true;
        const auto kind = classify(relativePath);
        if (auto it = assets.find(kind.name); it != assets.end()) return it->second;
        return systemEnabled(kind.owner);
    }

    [[nodiscard]] Status validate() const {
        for (const auto& [key, _] : groups)
            if (std::ranges::find(owners, key, &Entry::owner) == std::end(owners))
                return fail("Unknown hotReload group: " + key);
        for (const auto& [key, _] : systems)
            if (!validPart(key)) return fail("Invalid hotReload system name: " + key);
        for (const auto& [key, _] : assets)
            if (std::ranges::find(kinds, key, &Entry::name) == std::end(kinds))
                return fail("Unknown hotReload asset kind: " + key);
        for (const auto& [key, _] : files) {
            std::string_view path(key);
            for (;;) {
                auto slash = path.find('/');
                if (!validPart(path.substr(0, slash))) return fail("Invalid hotReload asset path: " + key);
                if (slash == path.npos) break;
                path.remove_prefix(slash + 1);
            }
        }
        return {};
    }

private:
    struct Entry { std::string_view name, owner; };
    static constexpr Entry owners[]{
        {"AlphaRenderer", "graphics"}, {"AlphaTexture", "graphics"},
        {"AlphaModel", "graphics"}, {"AlphaMaterial", "graphics"},
        {"AlphaLua", "scripts"}, {"GameScripts", "scripts"},
        {"AlphaUI", "ui"}, {"AlphaAudio", "audio"}, {"AlphaResources", "other"}
    };
    static constexpr Entry lua{"lua", "AlphaLua"}, shaders{"shaders", "AlphaRenderer"},
        graphics{"graphics", "AlphaRenderer"}, textures{"textures", "AlphaTexture"},
        materials{"materials", "AlphaMaterial"}, models{"models", "AlphaModel"},
        ui{"ui", "AlphaUI"}, fonts{"fonts", "AlphaUI"}, audio{"audio", "AlphaAudio"},
        other{"other", "AlphaResources"};
    static constexpr Entry kinds[]{lua, shaders, graphics, textures, materials, models, ui, fonts, audio, other};

    bool systemEnabled(std::string_view module) const noexcept {
        if (auto it = systems.find(module); it != systems.end()) return it->second;
        if (groups.empty()) return true;
        const auto found = std::ranges::find(owners, module, &Entry::name);
        const auto rule = groups.find(found == std::end(owners) ? "other" : found->owner);
        return rule == groups.end() || rule->second;
    }

    static bool validPart(std::string_view part) noexcept {
        return !part.empty() && part != "." && part != ".." && part.find_first_not_of(' ') != part.npos &&
               part.find_first_of("/\\:*?") == part.npos &&
               std::ranges::none_of(part, [](unsigned char c) { return c < 32 || c == 127; });
    }

    static Entry classify(std::string_view path) noexcept {
        const auto dot = path.rfind('.');
        if (dot == path.npos) return other;
        const auto suffix = path.substr(dot);
        char buffer[sizeof(".materials")];
        if (suffix.size() > sizeof(buffer)) return other;
        for (std::size_t i = 0; i < suffix.size(); ++i) {
            const auto c = suffix[i];
            buffer[i] = char(c >= 'A' && c <= 'Z' ? c + ('a' - 'A') : c);
        }
        const std::string_view ext(buffer, suffix.size());
        if (ext == ".lua") return lua;
        if (ext == ".ashader" || ext == ".slang" || ext == ".slangh" || ext == ".shade") return shaders;
        if (ext == ".json" || ext == ".cbor") {
            if (path.starts_with("ui/")) return ui;
            if (path.starts_with("graphics/") || path.substr(0, dot) == "graphics") return graphics;
        }
        if (ext == ".fnt" || (ext == ".png" && (path.substr(0, dot) == "ui/FiraSans" ||
                path.starts_with("fonts/") || path.starts_with("ui/fonts/")))) return fonts;
        if (ext == ".png" || ext == ".jpg" || ext == ".jpeg" || ext == ".bmp") return textures;
        if (ext == ".mat" || ext == ".materials") return materials;
        if (ext == ".obj" || ext == ".fbx") return models;
        if (ext == ".wav") return audio;
        return other;
    }
};

}
