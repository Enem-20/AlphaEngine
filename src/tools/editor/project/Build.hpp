#pragma once
#include "EditorProject.hpp"

#include <Alpha/Engine/System.hpp>
#include <future>
#include "GameBuild.hpp"

namespace Editor {
class Build {
    using Status = Alpha::Engine::Status;
    Output& output_;
    BuildReport completed_, working_;
    std::future<Status> pending_;
    enum class Target { Module, Game, Assets };
    Target target_{Target::Module};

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

    Status launch(Target target) {
        if (running()) return Alpha::Engine::fail("Build in progress");
        target_ = target;
        const auto& project = Editor::project;
        auto name = target == Target::Game ? project.name : project.target;
        if (target == Target::Assets) name += "Assets";
        else output_.post(Output::Build, "Building " + name);
        pending_ = std::async(std::launch::async, [this, project, target, name = std::move(name)]() -> Status {
            if (target == Target::Game) {
                PlatformProfiles profiles;
                working_.clear();
                if (auto status = profiles.open(project.root, project.build); !status) return status;
                GameBuildPlan plan(project, profiles);
                return GameBuild(output_, working_).run(project, profiles, plan, [&](const auto& args) { return run(args); });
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
    Status reloadAssets() { return launch(Target::Assets); }
    Status start(bool game = false) { return launch(game ? Target::Game : Target::Module); }
    bool ready() {
        return running() && pending_.wait_for(std::chrono::seconds(0)) == std::future_status::ready;
    }
    const BuildReport& report() const { return completed_; }
    Status finish() {
        auto result = pending_.get();
        if (standalone()) completed_ = std::move(working_);
        return result;
    }
};
}
