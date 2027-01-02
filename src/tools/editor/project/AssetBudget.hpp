#pragma once

#include "AssetAudit.hpp"
#include "BuildReport.hpp"
#include <Alpha/Engine/GameLimits.hpp>
#include <Alpha/Engine/SaveFile.hpp>
#include <algorithm>
#include <charconv>

namespace Editor {
// Use the same fixed-object staging rule as Scenes.cmake. These counts are
// for authored scenes before a game filters levels or adds generated objects.
class AssetBudget {
    using Key = AssetAudit::Key;
    using Bytes = AssetAudit::Bytes;
    using Path = std::filesystem::path;
    struct Limits {
        bool dynamic{};
        unsigned objects{Alpha::Engine::detail::DefaultGameLimits::objects};
        unsigned components{Alpha::Engine::detail::DefaultGameLimits::componentBytes};
        unsigned resources{Alpha::Engine::detail::DefaultGameLimits::resourceBytes};
        unsigned lua{Alpha::Engine::detail::DefaultGameLimits::luaBytes};
        unsigned instances{Alpha::Engine::detail::DefaultGameLimits::luaInstances};
        Alpha::Engine::WorldLimits world;
    };
    static constexpr Bytes ps1Ram = 2 * 1024 * 1024;
    // Keep these in step with MegaDrive/Cartridge.ld and Cartridge.hpp.
    static constexpr unsigned mdRam = 65536, mdBase = 0xff0000, mdStack = 4096 + 4;
    AssetAudit& report_;
    Key limits_{AssetAudit::none};

    void issue(std::string text) { report_.issues.push_back({std::move(text), limits_}); }
    void read(const Alpha::Json::Value& section, Limits& limits) {
        auto number = [&](const char* name, unsigned& value) {
            const auto* field = section.find(name);
            if (!field) return;
            auto* n = field->getIf<std::int64_t>();
            if (!n || *n < 1 || *n > 0xffffffffu) issue(std::string("Invalid positive integer for ") + name);
            else value = unsigned(*n);
        };
        number("objects", limits.objects);
        number("componentBytes", limits.components);
        number("resourceBytes", limits.resources);
        number("luaBytes", limits.lua);
        number("luaInstances", limits.instances);
        number("streamBytes", limits.world.streamBytes);
        number("worldStateBytes", limits.world.worldStateBytes);
        number("worldSlots", limits.world.worldSlots);
        number("worldReads", limits.world.worldReads);
        if (auto* entry = section.find("dynamic")) {
            if (auto* flag = entry->getIf<bool>()) limits.dynamic = *flag;
            else issue("Expected a boolean for dynamic");
        }
    }
    void target(std::string label, const Limits& limits, bool ps1, Bytes largest, Bytes second, Key scene) {
        auto& w = limits.world;
        if (w.worldSlots > w.maxSlots || w.worldReads > w.worldSlots)
            issue(label + " requires worldReads <= worldSlots <= " + std::to_string(w.maxSlots));
        if (ps1) {
            // Show the configured pool envelope independently of a linked
            // image. A game can choose not to instantiate optional systems.
            const Bytes pools = Bytes(limits.components) + limits.resources + w.streamBytes + w.worldStateBytes;
            add("PS1 preflight   /   component, resource, stream and state pools", pools, ps1Ram, true, limits_);
            add("PS1 preflight   /   Lua instances at configured capacity",
                Bytes(limits.lua) * limits.instances, ps1Ram, true, limits_);
            if (limits.dynamic) issue("PS1 requires static storage");
            if (w.worldReads > 1) issue("PS1 has one disc channel");
            if (w.streamBytes > ps1Ram || w.worldStateBytes > ps1Ram)
                issue("PS1 streaming or world state exceeds RAM");
        }
        if ((!limits.dynamic || ps1) && largest) {
            add(label + " staged objects", largest + second, limits.objects, false, scene);
            add(label + " reload objects", largest * 2, limits.objects, false, scene);
        }
    }
    void add(std::string label, Bytes used, Bytes limit, bool memory, Key source = AssetAudit::none) {
        if (used > limit) report_.issues.push_back({label + " over budget by " +
            std::to_string(used - limit) + (memory ? " bytes" : ""), source});
        report_.budgets.push_back({std::move(label), used, limit, memory, source});
    }
    bool video(const Path& path, const std::string& label) {
        Alpha::IO::InputFile file(path);
        std::string format, extra;
        unsigned patterns{}, available{}, colors{};
        if (!(file >> format >> patterns >> available >> colors) || format != "MDVIDEO1" ||
            !patterns || !available || patterns > 2048 || available > 2048 ||
            colors < 16 || colors > 64 || colors % 16) return false;
        std::vector<unsigned> words(colors);
        for (auto& word : words)
            if (!(file >> word) || (word & ~0x0eeeu)) return false;
        if (file >> extra) return false;
        add("Mega Drive VRAM   " + std::to_string(patterns) + " / " + std::to_string(available) +
            " tiles   " + label, patterns * 32, available * 32, true);
        add("Mega Drive palette banks   " + label, colors / 16, 4, false);
        report_.budgets.back().palette = std::move(words);
        return true;
    }
    bool emulator(const Path& path, const std::string& label) {
        std::error_code ec;
        if (std::filesystem::file_size(path,ec) > 4096) return false;
        auto text = Alpha::Engine::readDocumentFile(path);
        if (!text) return false;
        auto doc = Alpha::Engine::decodeDocument(*text, "json");
        if (!doc || !doc->getIf<Alpha::Json::Object>()) return false;
        auto field = [&]<class T>(const char* key, T) {
            auto* value = doc->find(key);
            return value ? value->getIf<T>() : nullptr;
        };
        auto* schema = field("schema", std::string{});
        auto* moving = field("moving", false);
        if (!schema || *schema != "AlphaRetro1" || !moving) return false;
        AssetAudit::Emulator profile;
        auto number = [&](const char* key, Bytes& out) {
            auto* n = field(key,std::int64_t{});
            if (!n || *n < 0) return false;
            out = Bytes(*n);
            return true;
        };
        if (!number("frames",profile.frames) || !number("budgetNs",profile.budget) ||
            !number("p50Ns",profile.p50) || !number("p95Ns",profile.p95) ||
            !number("p99Ns",profile.p99) || !number("peakNs",profile.peak) ||
            !number("late",profile.late) || !number("held",profile.held) || !number("ram",profile.ram) ||
            !number("width",profile.width) || !number("height",profile.height) ||
            !profile.frames || !profile.budget || !profile.width || !profile.height ||
            profile.p50 > profile.p95 || profile.p95 > profile.p99 || profile.p99 > profile.peak ||
            profile.held > profile.frames || profile.late > profile.frames) return false;
        profile.moving = *moving;
        profile.path = label;
        report_.emulator.push_back(std::move(profile));
        return true;
    }
    // A linker map alone is not enough to identify a Mega Drive build.
    // Only read sibling maps of cartridges with the engine signature.
    void cartridge(const Path& path, std::string label, std::stop_token stop) {
        Alpha::IO::InputFile file(path, Alpha::IO::binary);
        char header[0x1b2];
        if (!file.read(header, sizeof header) || std::string_view(header + 0x100, 16) != "SEGA MEGA DRIVE ") return;
        const bool sram = std::string_view(header + 0x1b0, 2) == "RA";
        std::error_code ec;
        const auto size = std::filesystem::file_size(path, ec);
        if (ec) return;
        add("Mega Drive ROM   " + label, size, sram ? 0x200000 : 0x400000, true);
        auto map = path.parent_path().parent_path() / path.filename();
        map.replace_extension(".map");
        if (!std::filesystem::is_regular_file(std::filesystem::symlink_status(map, ec))) return;
        Alpha::IO::InputFile input(map);
        std::string line;
        while (!stop.stop_requested() && Alpha::IO::getline(input, line)) {
            if (!line.contains("__bss_end = .")) continue;
            const auto start = line.find("0x");
            if (start == line.npos) break;
            unsigned end{};
            if (std::from_chars(line.data() + start + 2, line.data() + line.size(), end, 16).ec == std::errc{} &&
                end >= mdBase && end <= mdBase + mdRam)
                add("Mega Drive static RAM   " + label, end - mdBase, mdRam - mdStack, true);
            break;
        }
    }
public:
    explicit AssetBudget(AssetAudit& report) : report_(report) {}
    void scenes(const Path& root, Key config, Bytes largest, Bytes second, Key scene) {
        limits_ = config;
        Limits pc{.dynamic = true, .world = Alpha::Engine::desktopWorldLimits};
        Limits ps{.world = Alpha::Engine::ps1WorldLimits};
        if (config != AssetAudit::none) {
            auto text = Alpha::Engine::readDocumentFile(root / "limits.json");
            if (!text) return issue("Cannot read limits.json");
            auto doc = Alpha::Engine::decodeDocument(*text, "json");
            if (!doc || !doc->getIf<Alpha::Json::Object>()) return issue("Invalid limits.json");
            auto load = [&](const char* name, Limits& limits) {
                read(*doc, limits);
                if (auto* section = doc->find(name)) {
                    if (!section->getIf<Alpha::Json::Object>()) issue(std::string(name) + " must be an object");
                    else read(*section, limits);
                }
            };
            load("desktop", pc);
            load("ps1", ps);
        }
        target("Desktop", pc, false, largest, second, scene);
        target("PS1", ps, true, largest, second, scene);
    }
    // Inspect only the immediate profile folders. Never traverse SDK trees,
    // compiler caches or linked directories below build/.
    void linked(const Path& root, std::stop_token stop, auto&& pack) {
        namespace fs = std::filesystem;
        const auto build = root / "build";
        std::error_code ec;
        if (!fs::is_directory(fs::symlink_status(build, ec))) return;
        auto visit = [&](const Path& dir, auto&& callback) {
            std::error_code error;
            for (fs::directory_iterator it(dir, error), end; !error && it != end && !stop.stop_requested(); it.increment(error)) {
                std::error_code state;
                const auto type = it->symlink_status(state);
                if (!state && !fs::is_symlink(type)) callback(it->path(), type);
            }
        };
        visit(build, [&](const Path& profile, fs::file_status state) {
            if (!fs::is_directory(state)) return;
            visit(profile, [&](const Path& path, fs::file_status type) {
                auto label = [&](const Path& file) {
                    auto text = file.lexically_relative(build).generic_u8string();
                    return std::string(text.begin(), text.end());
                };
                if (fs::is_regular_file(type) && path.extension() == ".pak") {
                    pack(path, label(path));
                } else if (fs::is_regular_file(type) && path.extension() == ".memory") {
                    auto ram = BuildMemory::read(path);
                    if (ram) add("Linked RAM + reserve   " + label(path), ram->used + ram->reserve, ram->total, true);
                } else if (fs::is_regular_file(type) && path.extension() == ".mdvideo") {
                    if (!video(path, label(path))) report_.issues.push_back({"Invalid video report " + label(path)});
                } else if (fs::is_regular_file(type) && path.extension() == ".mdtiles") {
                    report_.patterns.push_back(path);
                } else if (fs::is_regular_file(type) && path.extension() == ".retroprofile") {
                    if (!emulator(path,label(path))) report_.issues.push_back({"Invalid emulator profile " + label(path)});
                } else if (fs::is_directory(type) && path.filename() == "bin") {
                    visit(path, [&](const Path& file, fs::file_status status) {
                        if (fs::is_regular_file(status) && file.extension() == ".bin")
                            cartridge(file, label(file), stop);
                    });
                }
            });
        });
    }
};
}
