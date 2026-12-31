#pragma once
#include "PlatformProfiles.hpp"

namespace Editor {
struct PlatformComparison {
    using Row = std::vector<std::string>;
    std::vector<Row> rows;
    explicit PlatformComparison(const PlatformProfiles &model) {
        Row header{"Capability"};
        for (auto &[id, p] : model.profiles)
            header.push_back(id);
        rows.push_back(std::move(header));
        auto add = [&](std::string title, auto read) {
            Row row{std::move(title)};
            for (auto &[id, p] : model.profiles)
                row.push_back(read(id));
            rows.push_back(std::move(row));
        };
        add("Target", [&](const auto &id) { return model.target(id).port.at("name"); });
        add("Build Game", [&](const auto &id) { return model.builds.contains(id) ? "Yes" : "No"; });
        add("Default profile",
            [&](const auto &id) { return model.active.at(model.profiles.at(id).base) == id ? "Yes" : "No"; });
        std::map<std::string, bool> facts;
        for (auto &[base, target] : model.targets)
            for (auto &[key, value] : target.facts)
                facts[key] = true;
        for (auto &[key, _] : facts)
            add(key, [&](const auto &id) {
                auto &info = model.target(id).facts;
                return info.contains(key) ? info.at(key) : "-";
            });
        for (auto &[key, label] : model.labels)
            add(label, [&](const auto &id) {
                auto &opt = model.target(id).options.at(key);
                if (opt.modes.size() == 1 && opt.initial == "OFF")
                    return std::string("Unavailable");
                auto value = model.mode(id, key);
                if (opt.accepts("PORTABLE") && value == "ON")
                    value = "Native";
                if (!opt.accepts("OFF"))
                    value += " (required)";
                return value;
            });
    }
    std::string csv() const {
        std::string result;
        for (auto &row : rows) {
            bool first = true;
            for (auto &cell : row) {
                if (!first)
                    result += ',';
                first = false;
                result += '"';
                for (char c : cell) {
                    if (c == '"')
                        result += '"';
                    result += c;
                }
                result += '"';
            }
            result += "\r\n";
        }
        return result;
    }
};

struct PlatformPort {
    static Alpha::Engine::Status create(const std::filesystem::path &root, const PlatformProfiles &model,
                                        const std::string &profile, const std::string &id) {
        using namespace Alpha::Engine;
        namespace fs = std::filesystem;
        if (!PlatformProfiles::identifier(id) || model.targets.contains(id))
            return fail("Enter a new platform ID");
        auto &target = model.target(profile);
        const auto &port = target.port;
        for (auto key : {"entry", "runtime", "arch", "abi", "triple"}) {
            auto &value = port.at(key);
            if (value.empty() ||
                value.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_.-") !=
                    value.npos)
                return fail("Invalid SDK target descriptor");
        }
        auto arch = port.at("arch");
        const auto provider = target.provider.empty() ? "GCC" : target.provider;
        auto descriptor = "alpha_register_platform(NAME " + id + " SYSTEM " + id + " ENTRY " + port.at("entry") +
                          " RUNTIME " + port.at("runtime") + " ARCHITECTURES " + arch + " PROVIDERS " + provider + ")\n" +
                          "alpha_register_target(PLATFORM " + id + " ARCH " + arch + " TRIPLE " + port.at("triple") +
                          " ABI " + port.at("abi") + " PROVIDER " + provider + " PRESET " + id + ")\n";
        auto support =
            "alpha_project_support(PROVIDER " + provider + " TARGETS " + id + "-" + arch + " HOSTS linux-x86_64 windows-x86_64)\n";
        std::string features;
        for (auto &[key, label] : model.labels) {
            if (key.empty() || key.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_") != key.npos)
                return fail("Invalid SDK feature");
            auto value = model.mode(profile, key);
            if (value != "ON" && value != "OFF" && value != "PORTABLE")
                return fail("Invalid feature mode");
            features += "set(ALPHA_GAME_" + key + " " + value + ")\n";
        }
        auto parent = root / "platforms";
        std::error_code ec;
        fs::create_directories(parent, ec);
        if (ec || fs::is_symlink(parent, ec) || ec)
            return fail("Cannot access project platforms");
        const auto folder = parent / id;
        if (fs::exists(folder, ec) || ec)
            return fail("Port already exists or is not writable");
        const auto staging = parent / ("." + id + ".tmp");
        if (!fs::create_directory(staging, ec))
            return fail("Cannot create temporary port directory");
        auto publish = [&]() -> Status {
            if (auto s = writeDocumentFile(staging / "game.features.cmake", features); !s)
                return s;
            if (auto s = writeDocumentFile(staging / "Project.cmake", support); !s)
                return s;
            if (auto s = writeDocumentFile(staging / "Platform.cmake", descriptor); !s)
                return s;
            if (fs::exists(folder, ec) || ec)
                return fail("Port already exists or is not writable");
            fs::rename(staging, folder, ec);
            if (ec)
                return fail("Cannot publish platform port");
            return {};
        };
        auto result = publish();
        if (!result)
            fs::remove_all(staging, ec);
        return result;
    }
};
}
