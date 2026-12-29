#pragma once

#include "BuildTable.hpp"
#include "GameBuildPlan.hpp"
#include "BuildCleanup.hpp"
#include "BuildOperation.hpp"
#include "Output.hpp"

namespace Editor {
class GameBuild {
    using Status = Alpha::Engine::Status;
    Output& output_;
    BuildReport& report_;

    Status execute(const EditorProject& project, const GameBuildPlan::Job& job, BuildOperation operation,
                   BuildResult& result, auto& run) {
        if (operation == BuildOperation::Clean) return clean(project, job);
        if (!job.error.empty())
            return Alpha::Engine::fail(job.error);
        if (!job.preflight.empty() && operation != BuildOperation::Reconfigure)
            if (auto status = run(job.preflight); !status) return status;
        if (!job.prepare.empty())
            if (auto status = run(job.prepare); !status)
                return status;
        if (operation == BuildOperation::Reconfigure) {
            BuildCleanup guard(project);
            if (auto status = guard.select({job.directory}); !status) return status;
            auto args = job.configure;
            args.emplace_back("--fresh");
            return run(args);
        }
        if (operation == BuildOperation::Rebuild)
            if (auto status = clean(project, job); !status) return status;
        if (auto status = run(job.configure); !status)
            return status;
        std::error_code ec;
        auto before = std::filesystem::file_time_type::min();
        if (!job.memory.empty())
            before = std::filesystem::last_write_time(job.memory, ec);
        auto status = run(job.compile);
        if (!job.memory.empty()) {
            if (status || before != std::filesystem::last_write_time(job.memory, ec))
                result.memory = BuildMemory::read(job.memory);
            if (status && !result.memory)
                return Alpha::Engine::fail("Missing RAM report. Update the target SDK.");
            if (result.memory && result.memory->free() < result.memory->reserve)
                return Alpha::Engine::fail("Runtime RAM reserve exceeded");
        }
        return status;
    }

    Status clean(const EditorProject& project, const GameBuildPlan::Job& job) {
        BuildCleanup cleanup(project);
        if (auto status = cleanup.select({job.directory}); !status) return status;
        if (cleanup.paths().empty()) return {};
        return cleanup.run([&](const auto& path) { output_.post(Output::Build, "Cleaning " + path); });
    }

  public:
    GameBuild(Output& output, BuildReport& report) : output_(output), report_(report) {}

    Status run(const EditorProject& project, const PlatformProfiles& profiles, const GameBuildPlan& plan,
               auto&& command) {
        return run(project, plan.selected(project, profiles), BuildOperation::Build, command);
    }
    Status run(const EditorProject& project, const std::vector<GameBuildPlan::Job>& jobs,
               BuildOperation operation, auto&& command) {
        report_.clear();
        if (jobs.empty()) return Alpha::Engine::fail("Select profiles in Platforms first");
        if (operation != BuildOperation::Build) {
            std::vector<GameBuildPlan::Path> paths;
            for (const auto& job : jobs) paths.push_back(job.directory);
            if (auto status = BuildCleanup(project).select(paths); !status) return status;
        }
        const std::string title(buildTitle(operation));
        const bool compiled = operation == BuildOperation::Build || operation == BuildOperation::Rebuild;
        unsigned failures{};
        for (const auto& job : jobs) {
            auto& result = report_.emplace_back();
            result.label = job.label;
            result.directory = (compiled ? job.output : job.directory).string();
            output_.post(Output::Build, "[" + std::to_string(report_.size()) + "/" +
                                            std::to_string(jobs.size()) + "] " + title + " / " + job.label);
            if (auto status = execute(project, job, operation, result, command); !status) {
                ++failures;
                result.error = status.error();
                output_.post(Output::Build, job.label + " failed - " + result.error, Output::Error);
            } else
                output_.post(Output::Build, job.label + (compiled ? " built in " : " / " + title + " / ") + result.directory);
        }
        output_.table(Output::Build, BuildTable::format(report_));
        if (failures)
            return Alpha::Engine::fail(title + " failed for " + std::to_string(failures) + " of " +
                                       std::to_string(jobs.size()) + " profiles. See Output.");
        return {};
    }
};
}
