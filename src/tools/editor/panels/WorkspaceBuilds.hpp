#pragma once
#include "Build.hpp"
#include "BuildConfirmation.hpp"
#include "PlatformPanel.hpp"
#include <memory>
#include <optional>

namespace Editor {
// A confirmation owns a snapshot of the selected jobs. Changing platform
// settings while it is visible must not change the targets being cleaned.
class WorkspaceBuilds {
    friend struct WorkspaceChecks;
    struct Pending {
        BuildOperation operation;
        std::vector<GameBuildPlan::Job> jobs;
        BuildConfirmation confirmation;
    };
    std::unique_ptr<PlatformPanel> panel_;
    std::optional<Pending> pending_;

  public:
    struct Closed {
        bool saved, build, releasesSaved, release;
        std::optional<BuildCleanup> cleanup;
    };
    bool platforms() const { return bool(panel_); }
    bool confirming() const { return pending_.has_value(); }
    bool active() const { return platforms() || confirming(); }
    bool typing() const { return panel_ && panel_->typing(); }

    Status open(const EditorProject& project, const BuildReport& report, bool releases = false,
                std::filesystem::path scene = {}) {
        auto panel = std::make_unique<PlatformPanel>();
        if (auto result = panel->open(project.root, project.build, report, releases, std::move(scene)); !result) return result;
        panel_ = std::move(panel);
        return {};
    }
    std::optional<Closed> drawPlatforms(Surface& ui, const auto& events, Window* window) {
        if (!panel_ || panel_->draw(ui, events, window)) return {};
        auto panel = std::move(panel_);
        return Closed{panel->saved(), panel->buildRequested(), panel->releasesSaved(), panel->releaseRequested(), panel->takeCleanup()};
    }
    Status request(const EditorProject& project, BuildOperation operation) {
        PlatformProfiles profiles;
        if (auto status = profiles.open(project.root, project.build); !status) return status;
        auto jobs = GameBuildPlan(project, profiles).selected(project, profiles);
        if (jobs.empty()) return fail("Select profiles in Platforms first");
        pending_.emplace(operation, std::move(jobs), BuildConfirmation{});
        return {};
    }
    void confirm(Surface& ui, Window* window, Build& build, auto save, auto report) {
        if (!pending_) return;
        const auto action = pending_->confirmation.draw(ui, window, pending_->operation, pending_->jobs);
        if (action == BuildConfirmation::Action::Wait) return;
        auto operation = pending_->operation;
        auto jobs = std::move(pending_->jobs);
        pending_.reset();
        if (action == BuildConfirmation::Action::Confirm && (operation == BuildOperation::Clean || save()))
            report(build.start(operation, std::move(jobs)), std::string(buildTitle(operation)) + " started");
    }
};
}
