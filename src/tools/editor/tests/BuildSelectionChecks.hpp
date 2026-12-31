#pragma once

#include <Alpha/Contracts/IO.hpp>
#include "BuildCleanup.hpp"
#include "GameBuildPlan.hpp"

namespace Editor {
inline Alpha::Engine::Status checkBuildSelection(const std::filesystem::path& root) {
    namespace fs = std::filesystem;
    using Alpha::Engine::fail;
    std::error_code ec;
    fs::create_directories(root, ec);
    if (ec) return fail("Cannot prepare build selection check");
    EditorProject project;
    project.root = fs::canonical(root, ec);
    if (ec) return fail("Missing test project");
    const auto base = project.root / "build";
    project.build = base / "linux-editor";
    PlatformProfiles profiles;
    profiles.host = "linux";
    auto directory = [&](const std::string& id) { return GameBuildPlan::directory(project.root, profiles, id); };
    const auto game = directory("linux"), port = directory("win_2"), ignored = directory("ps1");
    const auto empty = directory("empty"), missing = directory("missing"), cli = base / "linux-release";
    auto cache = [&](const fs::path& path, const fs::path& home) {
        fs::create_directories(path, ec);
        Alpha::IO::OutputFile(path / "CMakeCache.txt") << "CMAKE_HOME_DIRECTORY:INTERNAL=" << home.generic_string()
            << "\nCMAKE_CACHEFILE_DIR:INTERNAL=" << path.generic_string() << '\n';
        Alpha::IO::OutputFile(path / "output.bin") << "data";
    };
    auto kept = [](const fs::path& path) { return fs::is_regular_file(path / "output.bin"); };
    auto progress = [](const auto&) {};
    BuildCleanup plan(project);
    if (!plan.select({missing}) || !plan.paths().empty()) return fail("New build requires an existing cache");
    fs::create_directories(empty, ec);
    cache(game, project.root);
    cache(port, project.root);
    cache(ignored, project.root);
    cache(cli, project.root);
    cache(project.build, project.root);
    if (!plan.select({game, empty, port, missing, game}) || plan.paths() != std::vector{game, port} || plan.exits())
        return fail("Incorrect profile build selection");
    auto running = project;
    running.build = port;
    if (BuildCleanup(running).select({port})) return fail("Active module included in profile operation");
    for (const auto& invalid : {project.build, cli, project.root, base, base / "groups" / game.filename(),
                               base / ".." / "build" / game.filename(), base / "editor-game-bad.name-release"}) {
        if (plan.select({game, invalid}) || !plan.paths().empty()) return fail("Unsafe selection retained a build");
    }
    const auto foreign = directory("foreign"), loose = directory("loose");
    cache(foreign, cli);
    fs::create_directories(loose, ec);
    Alpha::IO::OutputFile(loose / "source.cpp") << "user file";
    if (plan.select({foreign}) || plan.select({loose}) || !fs::exists(loose / "source.cpp"))
        return fail("Accepted foreign or unmarked build directory");
    cache(foreign, project.root);
    Alpha::IO::OutputFile(foreign / "CMakeCache.txt", Alpha::IO::app)
        << "CMAKE_CACHEFILE_DIR:INTERNAL=" << cli.generic_string() << '\n';
    if (plan.select({foreign})) return fail("Accepted a cache from a different binary directory");

    const auto link = directory("linked");
    fs::create_directory_symlink(ignored, link, ec);
    if (!ec) {
        const auto redirected = directory("redirected"), files = directory("files");
        fs::create_directories(redirected, ec);
        fs::create_symlink(ignored / "CMakeCache.txt", redirected / "CMakeCache.txt", ec);
        if (ec) return fail("Cannot create cache link");
        cache(files, project.root);
        fs::create_directory_symlink(ignored, files / "CMakeFiles", ec);
        if (ec || plan.select({link}) || plan.select({redirected}) || plan.select({files}))
            return fail("Accepted a link in a CMake reset path");
        auto other = project;
        other.root = project.root / "second";
        fs::create_directories(other.root, ec);
        fs::create_directory_symlink(base, other.root / "build", ec);
        if (ec || BuildCleanup(other).select({GameBuildPlan::directory(other.root, profiles, "missing")}))
            return fail("Accepted a new build through a linked parent");
    }
    if (!plan.select({game, port})) return fail("Cannot select two builds");
    cache(port, cli);
    if (plan.run(progress) || !kept(game) || !kept(port)) return fail("Partial cleanup after cache change");
    cache(port, project.root);
    if (!plan.select({port}) || plan.run([&](const auto&) { cache(port, cli); }) || !kept(port))
        return fail("Build owner changed while reporting progress");
    cache(port, project.root);
    if (!plan.select({game, port}) || !plan.run(progress) || fs::exists(port) || fs::exists(game) ||
        !kept(ignored) || !kept(project.build) || !kept(cli) || !fs::is_empty(empty) || fs::exists(missing))
        return fail("Profile cleanup affected unrelated builds");
    if (!plan.scan() || !plan.exits() || !std::ranges::contains(plan.paths(), cli))
        return fail("Manual platform cleanup lost existing builds");
    return {};
}
}
