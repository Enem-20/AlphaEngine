#pragma once

#include "EditorProject.hpp"
#include "PlatformProfiles.hpp"
#include <cstdlib>
#include <Alpha/Contracts/IO.hpp>

namespace Editor {
struct GameBuildPlan {
    using Path = std::filesystem::path;
    using Args = std::vector<std::string>;
    struct Recipe {
        Path init, engine;
        std::string preset, bootstrap, error;
    };
    struct Job {
        std::string id, label, error;
        Path directory, output, memory;
        Args prepare, configure, compile;
        Args preflight;
    };

    static bool file(const Path& path) {
        std::error_code ec;
        return std::filesystem::is_regular_file(path, ec);
    }

    static std::set<std::string> presets(const Path& root, const char* key) {
        std::set<std::string> names;
        auto bytes = Alpha::Engine::readDocumentFile(root / "CMakePresets.json");
        if (!bytes)
            return names;
        auto json = Alpha::Json::Codec{}.parse(*bytes);
        auto* list = json ? json->find(key) : nullptr;
        auto* items = list ? list->getIf<Alpha::Json::Array>() : nullptr;
        if (items)
            for (auto& item : *items) {
                auto* name = item.find("name");
                if (auto* value = name ? name->getIf<std::string>() : nullptr)
                    names.insert(*value);
            }
        return names;
    }

    static std::string targetId(const std::string& base, const PlatformProfiles::Target& target) {
        return target.externalTarget.empty() ? base + "-" + target.port.at("arch") : target.externalTarget;
    }

    std::map<std::string, Recipe> recipes;
    GameBuildPlan(const EditorProject& project, const PlatformProfiles& model) {
        const Path package = "lib/cmake/AlphaEngine";
        const auto native = Path(project.sdk) / package;
        std::string source;
        if (!project.sdk.empty())
            Alpha::IO::getline(Alpha::IO::InputFile(native / "EditorSource.txt"), source);
        const Path engine(source);
        const auto workflows = engine.is_absolute() ? presets(engine, "workflowPresets") : std::set<std::string>{};
        const auto available = presets(project.root, "configurePresets");
        for (const auto& [base, target] : model.targets) {
            auto& recipe = recipes[base];
            if (base == model.host && !project.sdk.empty() && file(native / "LocalSDK.cmake")) {
                recipe.init = native / "LocalSDK.cmake";
                continue;
            }
            std::string key = "ALPHA_ENGINE_ROOT_" + base;
            for (char& c : key)
                if (c >= 'a' && c <= 'z')
                    c -= 'a' - 'A';
            if (auto* prefix = std::getenv(key.c_str()); prefix && *prefix) {
                recipe.init = Path(prefix) / package / "EditorTarget.cmake";
                if (!file(recipe.init))
                    recipe.error = "Missing EditorTarget.cmake in " + key;
                continue;
            }
            const auto& presetName = target.externalTarget.empty() ? base : target.externalTarget;
            const auto workflow = "sdk-" + presetName + "-release";
            auto local = engine / "build" / workflow / "install" / package / "EditorTarget.cmake";
            if (engine.is_absolute() && file(local)) {
                recipe.init = local;
                continue;
            }
            const auto bundled = project.root / "external/preloaded/implibs/AlphaEngine" /
                                 targetId(base, target) / "release" / package;
            auto preset = available.contains(presetName + "-release") ? presetName + "-release" : presetName;
            if (available.contains(preset) && file(bundled / "project/starter/PlatformProfiles.cmake")) {
                recipe.preset = preset;
            } else if (!target.externalTarget.empty()) {
                // The standalone library SDK does not provide a game entry point.
                recipe.error = "Set " + key + " to a game SDK with EditorTarget.cmake (" + presetName + ")";
            } else if (base != model.host && workflows.contains(workflow)) {
                recipe.engine = engine;
                recipe.init = local;
                recipe.bootstrap = workflow;
            } else {
                recipe.error = "Install " + workflow + " or provide an updated project SDK";
            }
        }
    }

    static Path directory(const Path& root, const PlatformProfiles& model, const std::string& id) {
        const auto folder = id == model.host ? "editor-game-release" : "editor-game-" + id + "-release";
        return root / "build" / folder;
    }

    std::vector<Job> selected(const EditorProject& project, const PlatformProfiles& model) const {
        std::vector<Job> jobs;
        jobs.reserve(model.builds.size());
        for (const auto& id : model.builds) jobs.push_back(job(project, model, id));
        return jobs;
    }

    static Path debugDirectory(const EditorProject& project) { return project.root / "build/editor-debug"; }
    static Path debugExecutable(const EditorProject& project) {
        auto binary = debugDirectory(project) / "bin" / project.name;
#if defined(_WIN32)
        binary += ".exe";
#endif
        return binary;
    }
    Job debug(const EditorProject& project, const PlatformProfiles& model) const {
        return job(project, model, model.active.at(model.host), true);
    }

    Job job(const EditorProject& project, const PlatformProfiles& model, const std::string& id, bool debug = false) const {
        const auto& profile = model.profiles.at(id);
        const auto& base = profile.base;
        const auto& target = model.targets.at(base);
        const auto& recipe = recipes.at(base);
        Job result;
        result.id = id;
        result.label = target.port.at("name") + " / " + id;
        result.error = recipe.error;
        if (!debug && !project.sdk.empty()) {
            const auto script = Path(project.sdk) / "lib/cmake/AlphaEngine/WorldPreflight.cmake";
            std::error_code error;
            if (file(script) && std::filesystem::is_directory(project.root / "assets/worlds", error))
                result.preflight = {project.cmake, "-DROOT=" + project.root.string(), "-DPLATFORM=" + base,
                                    "-P", script.string()};
        }
        result.directory = debug ? debugDirectory(project) : directory(project.root, model, id);
        result.output = target.output.empty() ? result.directory : result.directory / target.output;
        if (target.limited)
            result.memory = result.directory / (project.name + ".memory");
        if (!recipe.bootstrap.empty() && !file(recipe.init))
            result.prepare = {project.cmake, "-E",         "chdir",    recipe.engine.string(),
                              project.cmake, "--workflow", "--preset", recipe.bootstrap};
        auto& args = result.configure;
        if (recipe.init.empty())
            args = {project.cmake, "-E", "chdir", project.root.string(), project.cmake, "--preset", recipe.preset};
        else
            args = {project.cmake, "-S", project.root.string(), "-G", "Ninja", "-C", recipe.init.string()};
        args.insert(args.end(), {"-B", result.directory.string(), debug ? "-DCMAKE_BUILD_TYPE=Debug" : "-DCMAKE_BUILD_TYPE=Release", "-DALPHA_EDITOR=OFF",
                                 "-DALPHA_GAME_PROFILE=" + id, "-DALPHA_EDITOR_BUILD_BASE=" + base,
                                 "-DALPHA_MANAGED_TARGET=" + targetId(base, target)});
        // Pass defaults too, so reverting a profile clears its previous CMake cache values.
        if (target.desktopX64()) {
            for (std::size_t i = 0; i < profile.compiler.size(); ++i) {
                const auto& option = PlatformProfiles::compilerOptions[i];
                if (debug && std::string_view(option.key) != "CPU") continue;
                const auto value = option.values[profile.compiler[i]];
                if (value == "NATIVE" && base != model.host)
                    result.error = "Select an explicit CPU profile for cross-compiling " + id;
                args.push_back(std::string("-DALPHA_") + option.key + "=" + std::string(value));
            }
        }
        if (debug) args.insert(args.end(), {"-DALPHA_OPTIMIZATION=DEBUG", "-DALPHA_LTO=OFF"});
        result.compile = {project.cmake, "--build", result.directory.string(), "--target",
                          project.name + target.suffix};
        return result;
    }
};
}
