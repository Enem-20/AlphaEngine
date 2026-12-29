#pragma once
#include "ProjectBrowser.hpp"
#include <fstream>

namespace Editor {
inline Alpha::Engine::Status checkProjectLaunch(const std::filesystem::path& root) {
    namespace fs = std::filesystem;
    using Alpha::Engine::fail;
    std::error_code ec;
    auto project = root / "Test game";
    fs::create_directories(project, ec);
    fs::create_directories(root / "Assets", ec);
    if (ec || !(std::ofstream(project / ProjectLocation::marker) << "# test"))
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
    return {};
}
} // namespace Editor
