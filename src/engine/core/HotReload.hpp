#pragma once

#include <Alpha/Contracts/Result.hpp>
#if ALPHA_DOCUMENT_FORMATS
#include <Alpha/Engine/detail/DocumentFormat.hpp>
#endif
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
        return systemEnabled(kind.system.name, kind.system.group);
    }

    [[nodiscard]] Status validate() const {
        for (const auto& [key, _] : groups)
            if (std::ranges::find(owners, key, &System::group) == std::end(owners))
                return fail("Unknown hotReload group: " + key);
        for (const auto& [key, _] : systems)
            if (!validPart(key)) return fail("Invalid hotReload system name: " + key);
        for (const auto& [key, _] : assets)
            if (std::ranges::find(kinds, key, &Kind::name) == std::end(kinds))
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
    struct System { std::string_view name, group; };
    struct Kind { std::string_view name; const System& system; };
    static constexpr System renderer{"AlphaRenderer", "graphics"}, texture{"AlphaTexture", "graphics"},
        model{"AlphaModel", "graphics"}, material{"AlphaMaterial", "graphics"},
        luaModule{"AlphaLua", "scripts"}, uiModule{"AlphaUI", "ui"}, audioModule{"AlphaAudio", "audio"},
        resourcesModule{"AlphaResources", "other"};
    static constexpr System owners[]{
        renderer, texture, model, material, luaModule, {"GameScripts", "scripts"}, uiModule, audioModule, resourcesModule
    };
    static constexpr Kind lua{"lua", luaModule}, shaders{"shaders", renderer},
        graphics{"graphics", renderer}, textures{"textures", texture},
        materials{"materials", material}, models{"models", model},
        ui{"ui", uiModule}, fonts{"fonts", uiModule}, audio{"audio", audioModule},
        other{"other", resourcesModule};
    static constexpr Kind kinds[]{lua, shaders, graphics, textures, materials, models, ui, fonts, audio, other};

    bool systemEnabled(std::string_view module, std::string_view group = {}) const noexcept {
        if (auto it = systems.find(module); it != systems.end()) return it->second;
        if (groups.empty()) return true;
        if (group.empty()) {
            const auto found = std::ranges::find(owners, module, &System::name);
            group = found == std::end(owners) ? "other" : found->group;
        }
        const auto rule = groups.find(group);
        return rule == groups.end() || rule->second;
    }

    static bool validPart(std::string_view part) noexcept {
        return !part.empty() && part != "." && part != ".." && part.find_first_not_of(' ') != part.npos &&
               part.find_first_of("/\\:*?") == part.npos &&
               std::ranges::none_of(part, [](unsigned char c) { return c < 32 || c == 127; });
    }

    static Kind classify(std::string_view path) noexcept {
        const auto dot = path.rfind('.');
        if (dot == path.npos) return other;
        const auto suffix = path.substr(dot);
        char buffer[sizeof(".materials")];
        auto ext = suffix;
        if (suffix.size() <= sizeof(buffer)) {
            for (std::size_t i = 0; i < suffix.size(); ++i) {
                const auto c = suffix[i];
                buffer[i] = char(c >= 'A' && c <= 'Z' ? c + ('a' - 'A') : c);
            }
            ext = std::string_view(buffer, suffix.size());
        }
        if (ext == ".lua") return lua;
        if (ext == ".ashader" || ext == ".slang" || ext == ".slangh" || ext == ".shade" || ext == ".avariant")
            return shaders;
        if (ext == ".fnt" || (ext == ".png" && (path.substr(0, dot) == "ui/FiraSans" ||
                path.starts_with("fonts/") || path.starts_with("ui/fonts/")))) return fonts;
        if (ext == ".png" || ext == ".jpg" || ext == ".jpeg" || ext == ".bmp" || ext == ".atex") return textures;
        if (ext == ".mat" || ext == ".materials") return materials;
        if (ext == ".obj" || ext == ".fbx") return models;
        if (ext == ".wav") return audio;
        const bool uiPath = path.starts_with("ui/");
        if (!uiPath && !path.starts_with("graphics/") && path.substr(0, dot) != "graphics") return other;
        if (ext == ".json" || ext == ".cbor") return uiPath ? ui : graphics;
#if ALPHA_DOCUMENT_FORMATS
        if (detail::registeredDocument(ext)) return uiPath ? ui : graphics;
#endif
        return other;
    }
};

}
