#pragma once
#include "EditorProject.hpp"
#include "ProjectBrowser.hpp"
#include "ProjectCreation.hpp"
#include <Alpha/Contracts/IO.hpp>

namespace Editor {
inline Alpha::Engine::Status checkProjectCreation(const std::filesystem::path& root, const std::filesystem::path& sdk) {
    namespace fs = std::filesystem;
    using Alpha::Engine::fail;
    using Alpha::Engine::Status;
    using Creation = ProjectCreation;
    using Template = Creation::Template;
    for (auto name : {"", ".", "..", "Bad/Name", "Bad\\Name", "1Game", "a;b", "GameScripts", "all", "NUL", "COM1"})
        if (Creation::validate(name)) return fail("Unsafe or reserved project name accepted");
    if (!Creation::validate("My_Game2")) return fail("Valid project name rejected");
    std::error_code ec;
    auto parent = root / "Game projects";
    if (!fs::create_directory(parent, ec)) return fail("Cannot create launcher test folder");
    auto target = parent / "Sample";
    bool called = false;
    auto broken = [&](const fs::path& path) -> Status {
        called = true;
        fs::create_directory(path, ec);
        return fail("Stop during project generation");
    };
    if (Creation::publish(target, broken) || !called || !fs::is_empty(parent, ec))
        return fail("A failed project left partial files");
    called = false;
    if (!fs::create_directory(target, ec) || Creation::publish(target, broken) || called)
        return fail("An existing directory was reused");
    auto link = parent / "BrokenLink";
    fs::create_directory_symlink(parent / "missing", link, ec);
    if (!ec && (Creation::publish(link, broken) || called || !fs::is_symlink(link, ec)))
        return fail("An existing symlink was reused");
    auto race = parent / "Concurrent";
    auto collision = Creation::publish(race, [&](const fs::path& stage) -> Status {
        if (!fs::create_directory(stage, ec) || !fs::create_directory(race, ec) ||
            !(Alpha::IO::OutputFile(stage / ProjectLocation::marker) << "# game") ||
            !(Alpha::IO::OutputFile(stage / "CMakeLists.txt") << "# game") ||
            !(Alpha::IO::OutputFile(race / "other.txt") << "keep")) return fail("Cannot set up concurrent creation");
        return {};
    });
    if (collision || !fs::is_regular_file(race / "other.txt", ec) || ProjectLocation::containsProject(race))
        return fail("Project creation overwrote another directory");
    if (Creation::create(parent / "Missing", Template::Levels, parent) || fs::exists(parent / "Missing", ec))
        return fail("Missing SDK did not stop project creation");

    // Bundled games may run the checks without a native SDK installed.
    if (sdk.empty()) return {};
    for (auto layout : {Template::Levels, Template::Empty}) {
        const bool levels = layout == Template::Levels;
        auto game = parent / (levels ? "SampleLevels" : "Blank");
        if (auto s = Creation::create(game, layout, sdk); !s) return s;
        ProjectBrowser browser;
        if (!browser.visit(game) || !browser.isProject() || !fs::is_regular_file(game / "cmake/ManagedToolchain.cmake", ec) ||
            !fs::is_regular_file(game / "CMakePresets.json", ec) || !fs::is_regular_file(game / "src/main.cpp", ec) ||
            !fs::is_regular_file(game / "assets/scenes.json", ec) ||
            !fs::is_regular_file(game / "assets/scenes" / (levels ? "Lookout.json" : "Untitled.json"), ec) ||
            fs::exists(game / "external/preloaded", ec))
            return fail("Incomplete local project or wrong template");
    }
    return {};
}

inline Alpha::Engine::Status checkProjectLaunch(const std::filesystem::path& root) {
    namespace fs = std::filesystem;
    using Alpha::Engine::fail;
    std::error_code ec;
    auto project = root / "Test game";
    fs::create_directories(project, ec);
    fs::create_directories(root / "Assets", ec);
    if (ec || !(Alpha::IO::OutputFile(project / ProjectLocation::marker) << "# test"))
        return fail("Cannot prepare project browser test");
    ProjectBrowser browser;
    if (!browser.visit(root) || browser.isProject() || browser.folders().size() != 2 ||
        browser.folders()[0].name != "Test game" || !browser.folders()[0].project || browser.folders()[1].project)
        return fail("Project folders must be listed first");
    auto path = browser.resolve("\"Test game/game.features.cmake\"");
    if (!browser.visit(path) || !browser.isProject() || browser.visit(root / "missing") ||
        browser.directory() != ProjectLocation::root(project))
        return fail("Project drop or failed navigation changed selection");
    char program[] = "AlphaEditor", flag[] = "--project", frames[] = "--frames", count[] = "1";
    auto name = project.string();
    char* args[]{program, flag, name.data(), frames, count, nullptr};
    int argc = 5;
    auto parsed = ProjectLocation::requested(argc, args, root);
    if (!parsed || *parsed != browser.directory() || argc != 3 || args[1] != frames || args[2] != count || args[3])
        return fail("Project launch damaged options");
    auto empty = ProjectLocation::requested(argc, args, root);
    auto local = ProjectLocation::requested(argc, args, project);
    if (!empty || !empty->empty() || !local || *local != browser.directory() || argc != 3)
        return fail("Incorrect launcher or current project selection");
    char* positional[]{program, name.data(), nullptr};
    int n = 2;
    auto explicitRoot = ProjectLocation::requested(n, positional);
    if (!explicitRoot || *explicitRoot != *parsed || n != 1 || positional[1]) return fail("Invalid positional project");
    char* missing[]{program, flag, nullptr};
    n = 2;
    if (ProjectLocation::requested(n, missing, project)) return fail("Missing --project argument was accepted");
    return checkProjectCreation(fs::canonical(root, ec), Editor::project.sdk);
}
} // namespace Editor
