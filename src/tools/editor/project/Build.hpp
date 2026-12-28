#pragma once
#include "EditorProject.hpp"

#include <Alpha/Engine/System.hpp>
#include <future>
#include "GameBuild.hpp"
#include "BuildCleanup.hpp"

namespace Editor {
class Build {
    using Status = Alpha::Engine::Status;
    Output& output_;
    BuildReport completed_, working_;
    std::future<Status> pending_;
    enum class Target { Module, Game, Assets, Clean, Debug };
    Target target_{Target::Module};
    BuildOperation operation_{BuildOperation::Build};

    static void collectOutput(void* context, std::string_view text) {
        static_cast<Output::Stream*>(context)->append(text.data(), text.size());
    }
    Status run(const GameBuildPlan::Args& command) {
        std::vector<const char*> args;
        for (auto& arg : command) args.push_back(arg.c_str());
        Output::Stream lines(output_, Output::Build);
        auto status = Alpha::Engine::runProcess(
            std::span<const char* const>(args), collectOutput, &lines);
        lines.finish();
        return status;
    }

    Status launch(Target target, BuildOperation operation = BuildOperation::Build,
                  std::vector<GameBuildPlan::Job> jobs = {}) {
        if (running()) return Alpha::Engine::fail("Build in progress");
        target_ = target;
        operation_ = operation;
        const auto& project = Editor::project;
        auto name = target == Target::Game || target == Target::Debug ? project.name : project.target;
        if (target == Target::Assets) name += "Assets";
        else if (operation != BuildOperation::Build) output_.post(Output::Build, std::string(buildTitle(operation)) + " / " + name);
        else output_.post(Output::Build, "Building " + name);
        pending_ = std::async(std::launch::async, [this, project, target, name = std::move(name),
                                                  operation, jobs = std::move(jobs)]() -> Status {
            if (target == Target::Debug) {
                PlatformProfiles profiles;
                if (auto s = profiles.open(project.root, project.build); !s) return s;
                const auto job = GameBuildPlan(project, profiles).debug(project, profiles);
                if (!job.error.empty()) return Alpha::Engine::fail(job.error);
                if (!job.prepare.empty()) {
                    if (auto s = run(job.prepare); !s) return s;
                }
                if (auto s = run(job.configure); !s) return s;
                return run(job.compile);
            }
            if (target == Target::Game) {
                working_.clear();
                GameBuild builder(output_, working_);
                auto execute = [&](const auto& args) { return run(args); };
                if (operation != BuildOperation::Build) return builder.run(project, jobs, operation, execute);
                PlatformProfiles profiles;
                if (auto status = profiles.open(project.root, project.build); !status) return status;
                GameBuildPlan plan(project, profiles);
                return builder.run(project, profiles, plan, execute);
            }
            return run({project.cmake, "--build", project.build.string(), "--target", name});
        });
        return {};
    }

  public:
    explicit Build(Output& output) : output_(output) {}
    bool running() const { return pending_.valid(); }
    bool assetsOnly() const { return target_ == Target::Assets; }
    bool standalone() const { return target_ == Target::Game; }
    BuildOperation operation() const { return operation_; }
    bool cleaning() const { return target_ == Target::Clean; }
    Status clean(BuildCleanup plan) {
        if (running()) return Alpha::Engine::fail("Build in progress");
        if (plan.exits()) return Alpha::Engine::fail("Close the editor before removing its module");
        target_ = Target::Clean;
        pending_ = std::async(std::launch::async, [this, plan = std::move(plan)] {
            return plan.run([&](const auto& path) { output_.post(Output::Build, "Cleaning " + path); });
        });
        return {};
    }
    bool debugging() const { return target_ == Target::Debug; }
    Status debug() { return launch(Target::Debug); }
    Status reloadAssets() { return launch(Target::Assets); }
    Status start(bool game = false) { return launch(game ? Target::Game : Target::Module); }
    Status start(BuildOperation operation, std::vector<GameBuildPlan::Job> jobs) {
        return launch(Target::Game, operation, std::move(jobs));
    }
    bool ready() {
        return running() && pending_.wait_for(std::chrono::seconds(0)) == std::future_status::ready;
    }
    const BuildReport& report() const { return completed_; }
    Status finish() {
        auto result = pending_.get();
        if (cleaning()) completed_.clear();
        if (standalone()) completed_ = std::move(working_);
        return result;
    }
};
}
