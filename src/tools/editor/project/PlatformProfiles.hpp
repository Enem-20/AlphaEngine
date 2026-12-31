#pragma once
#include "EditorProject.hpp"

#include <Alpha/Engine/SaveFile.hpp>
#include <Alpha/Json/Json.hpp>
#include <algorithm>
#include <array>
#include <map>
#include <optional>
#include <ranges>
#include <set>
#include <span>
#include <vector>

namespace Editor {
class PlatformProfiles {
    using Value = Alpha::Json::Value;
    using Object = Alpha::Json::Object;
    using Path = std::filesystem::path;
    using Status = Alpha::Engine::Status;
    using Strings = std::map<std::string, std::string>;
    static const Object *fields(const Value &value, const std::string &key) {
        auto *item = value.find(key);
        return item ? item->getIf<Object>() : nullptr;
    }
    static std::string text(const Value &value) {
        auto *result = value.getIf<std::string>();
        return result ? *result : "";
    }
    static std::string get(const Value &value, const std::string &key) {
        auto *item = value.find(key);
        return item ? text(*item) : "";
    }
    Path file_;
    std::optional<std::string> original_;

  public:
    struct Option {
        std::string initial, reason;
        std::vector<std::string> modes;
        bool accepts(const std::string &mode) const { return std::ranges::contains(modes, mode); }
        bool toggleable() const { return modes.size() > 1 && accepts("OFF"); }
        std::string enabled() const { return accepts("PORTABLE") ? "PORTABLE" : "ON"; }
    };
    struct Target {
        Strings facts, port;
        std::string groups, suffix, output, externalTarget, provider;
        bool limited{};
        std::map<std::string, Option> options;
        bool desktopX64() const { return port.at("entry") == "DESKTOP" && port.at("arch") == "x86_64"; }
    };
    struct CompilerOption {
        const char *key, *label;
        std::span<const std::string_view> values, captions;
    };
    static constexpr std::string_view cpus[]{"DEFAULT", "X86_64", "X86_64_V2", "X86_64_V3", "X86_64_V4", "NATIVE"};
    static constexpr std::string_view cpuNames[]{"Default", "x86-64", "x86-64-v2", "x86-64-v3", "x86-64-v4", "Native"};
    static constexpr std::string_view optimizations[]{"AUTO", "BALANCED", "SPEED", "SIZE", "DEBUG"};
    static constexpr std::string_view optimizationNames[]{"Auto", "Balanced", "Speed", "Size", "Debug"};
    static constexpr std::string_view lto[]{"AUTO", "ON", "OFF"}, ltoNames[]{"Auto", "On", "Off"};
    static constexpr CompilerOption compilerOptions[]{
        {"CPU", "CPU profile", cpus, cpuNames},
        {"OPTIMIZATION", "Optimization", optimizations, optimizationNames},
        {"LTO", "Link-time optimization", lto, ltoNames},
    };
    struct Profile {
        std::string base;
        Strings overrides;
        std::array<int, std::size(compilerOptions)> compiler{};
    };
    std::string host;
    Strings labels, active;
    std::set<std::string> builds;
    std::map<std::string, Target> targets;
    std::map<std::string, Profile> profiles;

    static bool identifier(std::string_view id) {
        return !id.empty() && id.size() <= 32 && id.front() >= 'a' && id.front() <= 'z' &&
               id.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789_") == id.npos;
    }
    Status open(const Path &root, const Path &build) {
        using namespace Alpha::Engine;
        auto bytes = readDocumentFile(build / "editor.platforms.json");
        if (!bytes)
            return fail("Build Module with the updated SDK to load platform capabilities");
        auto schema = Alpha::Json::Codec{}.parse(*bytes);
        if (!schema)
            return fail(schema.error());
        auto *catalog = fields(*schema, "targets");
        auto *features = fields(*schema, "features");
        if (!catalog || catalog->empty() || !features || features->empty())
            return fail("Invalid platform catalog");
        for (auto &[key, label] : *features)
            labels[key] = text(label);
        for (auto &[id, entry] : *catalog) {
            auto *facts = fields(entry, "facts");
            auto *options = fields(entry, "options");
            if (!identifier(id) || !facts || !options)
                return fail("Invalid target " + id);
            auto &target = targets[id];
            target.groups = get(entry, "groups");
            target.externalTarget = get(entry, "target");
            target.provider = get(entry, "provider");
            if (target.externalTarget.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789_-") != id.npos ||
                (!target.provider.empty() && target.provider != "GCC" && target.provider != "LLVM" && target.provider != "MSVC"))
                return fail("Invalid toolchain for " + id);
            target.suffix = get(entry, "buildSuffix");
            target.output = get(entry, "output") == "." ? "" : "bin";
            target.limited = get(entry, "memoryReport") == "RAM1";
            for (auto key : {"name", "entry", "runtime", "arch", "abi", "triple"})
                target.port[key] = get(entry, key);
            for (auto &[key, value] : *facts)
                target.facts[key] = text(value);
            for (auto &[key, label] : labels) {
                auto it = options->find(key);
                if (it == options->end())
                    return fail("Missing platform option " + key);
                auto &option = target.options[key];
                option.initial = get(it->second, "default");
                option.reason = get(it->second, "reason");
                const auto modes = get(it->second, "modes");
                for (auto mode : std::views::split(modes, ','))
                    if (mode.begin() != modes.end()) option.modes.emplace_back(mode.begin(), mode.end());
                if (!option.accepts(option.initial))
                    return fail("Invalid default for " + key);
            }
            profiles[id] = {id, {}};
            active[id] = id;
        }
        host = get(*schema, "host");
        if (!targets.contains(host))
            return fail("Unknown editor host " + host);
        builds.insert(host);
        file_ = root / "game.platforms.json";
        std::error_code error;
        if (!std::filesystem::exists(file_, error) && !error)
            return {};
        auto source = Editor::project.files().read(file_);
        if (!source)
            return fail(source.error());
        original_ = std::move(*source);
        auto settings = Alpha::Json::Codec{}.parse(*original_);
        if (!settings)
            return fail(settings.error());
        auto *list = fields(*settings, "profiles");
        auto *selection = fields(*settings, "active");
        if (!list || !selection)
            return fail("Invalid game.platforms.json");
        for (auto &[id, entry] : *list) {
            auto base = get(entry, "base");
            auto *changes = fields(entry, "features");
            if (!identifier(id) || !targets.contains(base) || !changes || (targets.contains(id) && id != base))
                return fail("Invalid profile " + id);
            profiles[id] = {base, {}};
            for (auto &[key, value] : *changes)
                if (!set(id, key, text(value)))
                    return fail("Unsupported feature " + key + " in " + id);
            if (auto *compiler = entry.find("compiler")) {
                auto *options = compiler->getIf<Object>();
                if (!options || !target(id).desktopX64()) return fail("Invalid compiler settings for " + id);
                for (auto &[key, value] : *options) {
                    auto option = std::ranges::find(compilerOptions, key, &CompilerOption::key);
                    if (option == std::end(compilerOptions)) return fail("Unknown compiler option " + key);
                    auto choice = std::ranges::find(option->values, text(value));
                    if (choice == option->values.end()) return fail("Unsupported " + key + " in " + id);
                    profiles.at(id).compiler[option - compilerOptions] = int(choice - option->values.begin());
                }
            }
        }
        for (auto &[base, value] : *selection) {
            auto id = text(value);
            if (!profiles.contains(id) || profiles.at(id).base != base)
                return fail("Invalid profile for " + base);
            active[base] = id;
        }
        builds = {active.at(host)};
        if (auto *field = settings->find("build")) {
            auto *chosen = field->getIf<Alpha::Json::Array>();
            if (!chosen || chosen->empty()) return fail("Select at least one build profile");
            builds.clear();
            for (const auto &item : *chosen) {
                auto id = text(item);
                if (!profiles.contains(id) || !builds.insert(id).second)
                    return fail("Invalid or duplicate build profile " + id);
            }
        }
        return {};
    }
    const Target &target(const std::string &id) const { return targets.at(profiles.at(id).base); }
    const std::string &mode(const std::string &id, const std::string &key) const {
        auto &changes = profiles.at(id).overrides;
        auto it = changes.find(key);
        return it == changes.end() ? target(id).options.at(key).initial : it->second;
    }
    bool set(const std::string &id, const std::string &key, const std::string &value) {
        if (!profiles.contains(id) || !labels.contains(key))
            return false;
        auto &option = target(id).options.at(key);
        if (!option.accepts(value))
            return false;
        auto &changes = profiles.at(id).overrides;
        if (id == profiles.at(id).base && option.initial == value)
            changes.erase(key);
        else
            changes[key] = value;
        return true;
    }
    bool clone(const std::string &source, const std::string &id) {
        if (!identifier(id) || !profiles.contains(source) || profiles.contains(id))
            return false;
        Profile copy{profiles.at(source).base, {}, profiles.at(source).compiler};
        for (auto &[key, label] : labels)
            copy.overrides[key] = mode(source, key);
        return profiles.emplace(id, std::move(copy)).second;
    }
    Status save() {
        using namespace Alpha::Engine;
        if (builds.empty()) return fail("Select at least one build profile");
        Alpha::Json::Array queue;
        for (const auto &id : builds) {
            if (!profiles.contains(id)) return fail("Unknown build profile " + id);
            queue.emplace_back(id);
        }
        std::error_code ec;
        if (original_) {
            auto disk = Editor::project.files().read(file_);
            if (!disk || *disk != *original_)
                return fail("Profiles changed on disk. Reopen Platforms.");
        } else if (std::filesystem::exists(file_, ec) || ec)
            return fail("Profile file already exists or is inaccessible");
        Object selection, list;
        for (auto &[base, id] : active)
            if (id != base)
                selection[base] = id;
        for (auto &[id, p] : profiles) {
            Object compiler;
            for (std::size_t i = 0; i < p.compiler.size(); ++i)
                if (p.compiler[i]) compiler[compilerOptions[i].key] = std::string(compilerOptions[i].values[p.compiler[i]]);
            if (id == p.base && p.overrides.empty() && compiler.empty()) continue;
            Object changes;
            for (auto &[key, value] : p.overrides)
                changes[key] = value;
            Object entry{{"base", p.base}, {"features", std::move(changes)}};
            if (!compiler.empty()) entry["compiler"] = std::move(compiler);
            list[id] = std::move(entry);
        }
        auto json =
            Alpha::Json::Codec{}.serialize(Object{{"active", std::move(selection)}, {"profiles", std::move(list)},
                                                  {"build", std::move(queue)}});
        if (!json)
            return fail(json.error());
        json->push_back('\n');
        if (auto status = original_ ? Editor::project.files().write(file_, *original_, *json)
                                    : createDocumentFile(file_, *json); !status)
            return status;
        original_ = std::move(*json);
        return {};
    }
};
}
