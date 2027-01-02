#pragma once

#include "GameBuild.hpp"
#include "ReleaseSettings.hpp"

namespace Editor {
struct ReleaseBuild {
    using Status = Alpha::Engine::Status;

    static Status run(const EditorProject& project, Output& output, BuildReport& report, auto&& execute) {
        namespace fs = std::filesystem;
        report.clear();
        const auto sdk = fs::path(project.sdk) / "lib/cmake/AlphaEngine";
        const auto script = sdk / "scripts/game/BuildReleases.cmake";
        if (project.sdk.empty() || !GameBuildPlan::file(script))
            return Alpha::Engine::fail("Update the editor SDK to build releases");
        GameBuildPlan::Args args{project.cmake, "-DROOT=" + project.root.string(),
            "-DGAME=" + project.name, "-DEDITOR_SDK=" + project.sdk};
        const bool plan = GameBuildPlan::file(project.root / "game.releases.cmake");
        PlatformProfiles profiles;
        if (!plan)
            if (auto s = profiles.open(project.root, project.build); !s) return s;
        ReleaseSettings settings;
        std::error_code ec;
        if (std::filesystem::exists(project.root / "game.releases.json",ec) || ec) {
            if (auto s = settings.open(project.root,profiles,project); !s) return s;
            if (auto s = settings.validate(); !s) return s;
            settings.arguments(args);
            if (!plan) {
                profiles.builds.clear();
                for (const auto& target : settings.targets)
                    if (target.enabled && !target.sharedCartridge && target.id != "android")
                        profiles.builds.insert(target.profileId());
            }
        }
        if (!plan) {
            // Reuse the editor's compiler settings, toolchain bootstrap and RAM checks.
            GameBuildPlan recipes(project,profiles);
            auto jobs = recipes.selected(project, profiles);
            if (settings.androidEnabled()) {
                const auto& host = profiles.active.at(profiles.host);
                auto prepare = recipes.job(project,profiles,host);
                if (!profiles.builds.contains(host)) {
                    if (!prepare.error.empty()) return Alpha::Engine::fail(prepare.error);
                    if (!prepare.prepare.empty())
                        if (auto s = execute(prepare.prepare); !s) return s;
                    if (auto s = execute(prepare.configure); !s) return s;
                }
                args.push_back("-DANDROID_PREPARED=" + prepare.directory.filename().string());
            }
            std::string selected;
            for (const auto& job : jobs) {
                const auto& profile = profiles.profiles.at(job.id);
                const auto& target = profiles.targets.at(profile.base);
                if (!selected.empty()) selected += ';';
                selected += profile.base + "," + target.port.at("arch") + "," +
                            job.directory.filename().string() + "," + job.id;
            }
            GameBuild builder(output, report);
            if (!jobs.empty() || !(settings.androidEnabled() || settings.cartridgeEnabled()))
                if (auto s = builder.run(project, jobs, BuildOperation::Build, execute); !s) return s;
            args.push_back("-DSELECTED=" + selected);
        }
        args.insert(args.end(), {"-P", script.string()});
        auto& result = report.emplace_back();
        result.label = "Release packages";
        result.directory = (project.root / "build/dist").string();
        auto status = execute(args);
        if (!status) result.error = status.error();
        output.table(Output::Build, BuildTable::format(report));
        return status;
    }
};
}
