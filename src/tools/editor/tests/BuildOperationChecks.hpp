#pragma once

#include "GameBuild.hpp"

namespace Editor {
inline Alpha::Engine::Status checkBuildOperations(const std::filesystem::path& root) {
    namespace fs = std::filesystem;
    using namespace Alpha::Engine;
    using Job = GameBuildPlan::Job;
    using Args = GameBuildPlan::Args;
    using Op = BuildOperation;
    EditorProject project;
    project.root = root;
    project.build = root / "build/linux-editor";
    auto profile = [&](std::string id) {
        auto dir = root / "build" / ("editor-game-" + id + "-release");
        return Job{.id = id, .label = id, .directory = dir, .output = dir / "game.bin",
                   .configure = {"cmake", "-B", dir.string()}, .compile = {"cmake", "--build", dir.string()}};
    };
    const auto a = profile("one"), b = profile("two"), other = profile("other");
    const std::vector<Job> jobs{a, b};
    auto configure = [&](const Job& job, const fs::path& owner) {
        return writeDocumentFile(job.directory / "CMakeCache.txt",
            "CMAKE_HOME_DIRECTORY:INTERNAL=" + owner.generic_string() + "\nCMAKE_CACHEFILE_DIR:INTERNAL=" +
            job.directory.generic_string() + "\n");
    };
    for (const auto& job : {a, b, other}) {
        if (auto s = configure(job, root); !s) return s;
        if (auto s = writeDocumentFile(job.output, "old"); !s) return s;
    }
    if (auto s = writeDocumentFile(a.directory / "editor.layout", "old game data"); !s) return s;
    Output output;
    BuildReport report;
    GameBuild build(output, report);
    std::vector<Args> calls;
    auto command = [&](const Args& args) -> Status {
        calls.push_back(args);
        for (const auto& job : jobs) {
            if (args == job.configure) {
                if (fs::exists(job.directory)) return fail("Rebuild retained previous outputs");
                return configure(job, root);
            }
            if (args == job.compile) return writeDocumentFile(job.output, "new");
        }
        return {};
    };
    auto first = a.configure, second = b.configure;
    auto oversized = a;
    oversized.preflight = {"cmake", "-P", "WorldPreflight.cmake"};
    if (build.run(project, {oversized}, Op::Rebuild, [&](const Args& args) -> Status {
            calls.push_back(args);
            return fail("Test world exceeds RAM budget");
        }) || calls != std::vector<Args>{oversized.preflight} || readDocumentFile(a.output) != "old")
        return fail("World preflight must precede removal of the previous build");
    calls.clear();
    first.emplace_back("--fresh");
    second.emplace_back("--fresh");
    if (!build.run(project, jobs, Op::Reconfigure, command) || calls != std::vector<Args>{first, second} ||
        readDocumentFile(a.output) != "old" || readDocumentFile(b.output) != "old")
        return fail("Reset CMake must only reconfigure both selected profiles");
    calls.clear();
    if (!build.run(project, jobs, Op::Rebuild, command) || report.size() != 2 ||
        calls != std::vector<Args>{a.configure, a.compile, b.configure, b.compile} ||
        readDocumentFile(a.output) != "new" || readDocumentFile(b.output) != "new")
        return fail("Rebuild did not clean, configure and compile in order");
    calls.clear();
    if (auto s = configure(b, a.directory); !s) return s;
    for (auto operation : {Op::Clean, Op::Rebuild, Op::Reconfigure})
        if (build.run(project, jobs, operation, command) || !calls.empty() || !fs::exists(a.output))
            return fail("An invalid profile did not prevent changes to the whole selection");
    if (auto s = configure(b, root); !s) return s;
    if (!build.run(project, jobs, Op::Clean, command) || !build.run(project, jobs, Op::Clean, command) ||
        !calls.empty() || fs::exists(a.directory) || fs::exists(b.directory) || readDocumentFile(other.output) != "old")
        return fail("Clean must ignore missing and unselected builds without invoking CMake");
    return {};
}
}
