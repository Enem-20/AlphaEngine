#pragma once

#include "BuildTable.hpp"
#include "GameBuildPlan.hpp"
#include "Output.hpp"

namespace Editor {
class GameBuild {
    using Status = Alpha::Engine::Status;
    Output& output_;
    BuildReport& report_;

    static Status execute(const GameBuildPlan::Job& job, BuildResult& result, auto& run) {
        if (!job.error.empty())
            return Alpha::Engine::fail(job.error);
        if (!job.prepare.empty())
            if (auto status = run(job.prepare); !status)
                return status;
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

  public:
    GameBuild(Output& output, BuildReport& report) : output_(output), report_(report) {}

    Status run(const EditorProject& project, const PlatformProfiles& profiles, const GameBuildPlan& plan,
               auto&& command) {
        report_.clear();
        unsigned failures{};
        for (const auto& id : profiles.builds) {
            auto job = plan.job(project, profiles, id);
            auto& result = report_.emplace_back();
            result.label = job.label;
            result.directory = job.output.string();
            output_.post(Output::Build, "[" + std::to_string(report_.size()) + "/" +
                                            std::to_string(profiles.builds.size()) + "] Building " + job.label);
            if (auto status = execute(job, result, command); !status) {
                ++failures;
                result.error = status.error();
                output_.post(Output::Build, job.label + " failed - " + result.error, Output::Error);
            } else
                output_.post(Output::Build, job.label + " built in " + result.directory);
        }
        output_.table(Output::Build, BuildTable::format(report_));
        if (failures)
            return Alpha::Engine::fail(std::to_string(failures) + " of " + std::to_string(profiles.builds.size()) +
                                       " game builds failed. See Output.");
        return {};
    }
};
}
