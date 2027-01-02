#pragma once

#include "GameBuildPlan.hpp"
#include "CartridgeSources.hpp"
#include <Alpha/Engine/System.hpp>

namespace Editor {
// Release selections are separate from the profiles used for Build Game.
// The manifest owns the build recipes. The editor stores only user choices.
class ReleaseSettings {
    using Status = Alpha::Engine::Status;
    using Path = std::filesystem::path;
    using Value = Alpha::Json::Value;
    using Object = Alpha::Json::Object;
    using Array = Alpha::Json::Array;
    static constexpr std::string_view optimizations[]{"AUTO","BALANCED","SPEED","SIZE"};

public:
    struct Target {
        std::string id, title;
        bool enabled;
        bool sharedCartridge{};
        // Custom profiles may reuse a package name. A profile name cannot
        // contain ':', so the saved keys remain distinct.
        std::string profileId() const { return id.starts_with("profile:") ? id.substr(8) : id; }
    };
    struct Android {
        bool armv7{true}, arm64{true}, universal{true}, luaJit{true}, customKey{};
        int minApi{21}, targetApi{36}, optimization{};
        std::string keystore, keyAlias;
    } android;
    std::vector<Target> targets;
    CartridgeSources sources;
    bool manifest{};

private:
    Path file_;
    std::optional<std::string> original_;

    Status catalog(const EditorProject& project) {
        using namespace Alpha::Engine;
        const auto script = Path(project.sdk) / "lib/cmake/AlphaEngine/scripts/game/ReleaseCatalog.cmake";
        if (project.sdk.empty() || !GameBuildPlan::file(script))
            return fail("Update the editor SDK to select release platforms");
        const std::string root = "-DROOT=" + file_.parent_path().string(), game = "-DGAME=" + project.name;
        const std::string sdk = "-DEDITOR_SDK=" + project.sdk, driver = script.string();
        const char* args[]{project.cmake.c_str(),root.c_str(),game.c_str(),sdk.c_str(),"-P",driver.c_str()};
        std::string log;
        if (auto s = runProcess(args, [](void* context, std::string_view piece) {
                static_cast<std::string*>(context)->append(piece);
            }, &log); !s)
            return fail("Cannot read game.releases.cmake. " + (log.empty() ? s.error() : log));
        static constexpr std::pair<std::string_view,std::string_view> platforms[]{
            {"linux","Linux"}, {"windows","Windows"}, {"android","Android"},
            {"ps1","PlayStation (PS1)"}, {"megadrive","Sega Mega Drive / Genesis"}
        };
        for (auto [id,title] : platforms) {
            const auto key = "ALPHA_RELEASE_TARGET=" + std::string(id) + ",";
            const bool enabled = log.contains(key + "FALSE");
            if (enabled || log.contains(key + "TRUE"))
                targets.push_back({std::string(id),std::string(title),enabled});
        }
        if (targets.empty()) return fail("No release targets in game.releases.cmake");
        return {};
    }

    Status readAndroid(const Value& data) {
        using namespace Alpha::Engine;
        if (!data.getIf<Object>()) return fail("Expected an Android settings object");
        auto read = [&](const char* name, auto& output) {
            const auto* field = data.find(name);
            if (!field) return true;
            using T = std::remove_cvref_t<decltype(output)>;
            if constexpr (std::same_as<T,int>) {
                auto* value = field->getIf<std::int64_t>();
                if (!value || *value < 21 || *value > 36) return false;
                output = int(*value);
            } else {
                auto* value = field->getIf<T>();
                if (!value) return false;
                output = *value;
            }
            return true;
        };
        auto& a = android;
        std::string mode = "AUTO", sign = "DEBUG";
        if (!read("armv7",a.armv7) || !read("arm64",a.arm64) || !read("minApi",a.minApi) ||
            !read("targetApi",a.targetApi) || !read("luaJit",a.luaJit) || !read("optimization",mode) ||
            !read("signing",sign) || !read("keystore",a.keystore) || !read("keyAlias",a.keyAlias))
            return fail("Invalid Android option in game.releases.json");
        a.universal = a.arm64 && a.armv7;
        if (!read("universal",a.universal)) return fail("Invalid universal APK option");
        auto it = std::ranges::find(optimizations, mode);
        if (it == std::end(optimizations)) return fail("Unknown Android optimization");
        a.optimization = int(it - optimizations);
        if (sign != "DEBUG" && sign != "KEYSTORE") return fail("Unknown APK signing mode");
        a.customKey = sign == "KEYSTORE";
        return {};
    }

    Status load(const ProjectFiles& files) {
        using namespace Alpha::Engine;
        std::error_code error;
        if (!std::filesystem::exists(file_,error) && !error) return {};
        auto source = files.read(file_);
        if (!source) return fail(source.error());
        original_ = std::move(*source);
        auto settings = Alpha::Json::Codec{}.parse(*original_);
        if (!settings) return fail("game.releases.json: " + settings.error());
        auto* field = settings->find("platforms");
        auto* ids = field ? field->getIf<Array>() : nullptr;
        if (!ids) return fail("Missing platforms array in game.releases.json");
        for (auto& t : targets) t.enabled = false;
        for (const auto& item : *ids) {
            auto* id = item.getIf<std::string>();
            if (!id) return fail("Expected a release platform name");
            auto it = std::ranges::find(targets,*id,&Target::id);
            // Older editors saved desktop profiles named "megadrive" as-is.
            if (it == targets.end() && *id == "megadrive")
                it = std::ranges::find(targets,std::string_view("profile:megadrive"),&Target::id);
            if (it == targets.end() || it->enabled) return fail("Unknown or duplicate release platform " + *id);
            it->enabled = true;
        }
        if (auto* data = settings->find("android")) return readAndroid(*data);
        return {};
    }

public:
    // Only expose packages that have no ordinary build profile. The Android
    // package combines multiple profiles and has its own signing settings.
    std::vector<Target> packages(const PlatformProfiles& profiles) const {
        std::vector<Target> result;
        for (const auto& t : targets)
            if (t.id == "android" || t.sharedCartridge || (manifest && !profiles.targets.contains(t.id)))
                result.push_back(t);
        return result;
    }

    Status open(const Path& root, const PlatformProfiles& profiles, const EditorProject& project = Editor::project) {
        *this = {};
        file_ = root / "game.releases.json";
        manifest = GameBuildPlan::file(root / "game.releases.cmake");
        if (manifest) {
            if (auto status = catalog(project); !status) return status;
        } else {
            for (const auto& [id, profile] : profiles.profiles) {
                const auto& base = profile.base;
                if (base == "linux" || base == "windows" || base.starts_with("linux_") ||
                    base.starts_with("windows_") || base == "ps1" || base == "megadrive")
                    targets.push_back({id == "android" || (id == "megadrive" && id != base) ? "profile:" + id : id,
                        id == base ? profiles.target(id).port.at("name") : id, profiles.builds.contains(id)});
            }
            if (GameBuildPlan::file(root / "android/Build.cmake"))
                targets.push_back({"android","Android",false});
            if (!profiles.targets.contains("megadrive") && GameBuildPlan::file(root / "game.megadrive.json"))
                addCartridge(false);
        }
        return load(project.files());
    }
    bool cartridgeEnabled() const {
        return std::ranges::any_of(targets, [](const Target& t) { return t.sharedCartridge && t.enabled; });
    }
    bool hasCartridge() const {
        return std::ranges::any_of(targets, [](const Target& t) { return t.sharedCartridge || t.id == "megadrive"; });
    }
    Status createCartridge(const Path& scene) {
        using namespace Alpha::Engine;
        const auto root = file_.parent_path();
        const auto relative = scene.lexically_relative(root);
        if (hasCartridge() || relative.empty() || *relative.begin() != "assets" ||
            std::ranges::find(relative, Path("..")) != relative.end() || scene.extension() != ".json" ||
            !GameBuildPlan::file(scene)) return fail("Select a saved 2D scene under assets first");
        const auto path = relative.generic_u8string();
        Object config{{"scene", std::string(path.begin(), path.end())}, {"components",Array{}}, {"systems",Array{}}};
        if (auto s = sources.stage(root / "game.megadrive.json", std::move(config)); !s) return s;
        addCartridge(true);
        return {};
    }
    bool androidEnabled() const {
        return std::ranges::any_of(targets, [](auto& t) { return t.id=="android" && t.enabled; });
    }
    Status validate() const {
        using namespace Alpha::Engine;
        if (std::ranges::none_of(targets, &Target::enabled)) return fail("Select at least one release platform");
        const auto& a = android;
        if (a.optimization < 0 || unsigned(a.optimization) >= std::size(optimizations))
            return fail("Invalid Android optimization");
        if (!androidEnabled()) return {};
        if (!a.armv7 && !a.arm64) return fail("Select at least one Android ABI");
        if (a.universal && !(a.armv7 && a.arm64)) return fail("Universal APK needs both ABIs");
        if (a.minApi < 21 || a.targetApi > 36 || a.minApi > a.targetApi)
            return fail("Expected 21 <= minimum API <= target API <= 36");
        if (a.customKey) {
            if (a.keystore.empty() || a.keystore.find_first_of(";\r\n") != std::string::npos ||
                a.keystore.contains('\0') || a.keystore.ends_with('\\'))
                return fail("Enter a keystore file path without semicolons or line breaks");
            if (a.keyAlias.empty() || a.keyAlias.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_.+-") != std::string::npos)
                return fail("Enter a key alias using letters, digits, dots, underscores, + or -");
        }
        return {};
    }
    Status save() {
        using namespace Alpha::Engine;
        if (auto s = validate(); !s) return s;
        Array selected;
        for (const auto& t : targets) if (t.enabled) selected.emplace_back(t.id);
        Object config{{"platforms",std::move(selected)}};
        if (std::ranges::find(targets,std::string_view("android"),&Target::id) != targets.end()) {
            const auto& a = android;
            Object settings{{"arm64",a.arm64},{"armv7",a.armv7},{"universal",a.universal},
                {"minApi",a.minApi},{"targetApi",a.targetApi},{"luaJit",a.luaJit},
                {"optimization",optimizations[a.optimization]}, {"signing",a.customKey ? "KEYSTORE" : "DEBUG"}};
            if (a.customKey) {
                settings["keystore"] = a.keystore;
                settings["keyAlias"] = a.keyAlias;
            }
            config["android"] = std::move(settings);
        }
        auto json = Alpha::Json::Codec{}.serialize(std::move(config));
        if (!json) return fail(json.error());
        json->push_back('\n');
        auto& files = Editor::project.files();
        if (original_) {
            auto disk = files.read(file_);
            if (!disk || *disk != *original_) return fail("Release settings changed on disk. Reopen Platforms.");
        }
        if (auto s = sources.save(); !s) return s;
        if (original_ && *original_ == *json) return {};
        if (auto s = original_ ? files.write(file_, *original_, *json) : createDocumentFile(file_, *json); !s) return s;
        original_ = std::move(*json);
        return {};
    }
    void arguments(GameBuildPlan::Args& args) const {
        if (manifest) {
            std::string list;
            for (const auto& target : targets) if (target.enabled) {
                if (!list.empty()) list += ';';
                list += target.id;
            }
            args.push_back("-DALPHA_RELEASE_PLATFORMS=" + list);
        } else if (cartridgeEnabled()) args.push_back("-DALPHA_RELEASE_MEGADRIVE=ON");
        if (!androidEnabled()) return;
        const auto& a = android;
        auto add = [&](std::string key, std::string value) {
            args.push_back("-DALPHA_ANDROID_" + key + "=" + value);
        };
        add("ARMV7",a.armv7 ? "ON" : "OFF");
        add("ARM64",a.arm64 ? "ON" : "OFF");
        add("UNIVERSAL",a.universal ? "ON" : "OFF");
        add("MIN_API",std::to_string(a.minApi));
        add("TARGET_API",std::to_string(a.targetApi));
        add("LUAJIT",a.luaJit ? "ON" : "OFF");
        add("OPTIMIZATION",std::string(optimizations[a.optimization]));
        add("SIGNING",a.customKey ? "KEYSTORE" : "DEBUG");
        if (a.customKey) {
            add("KEYSTORE",a.keystore);
            add("KEY_ALIAS",a.keyAlias);
        }
    }
private:
    void addCartridge(bool enabled) {
        targets.push_back({"megadrive", "Sega Mega Drive / Genesis", enabled, !manifest});
    }
};
}
