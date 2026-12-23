#pragma once

#include "ProjectChanges.hpp"
#include <atomic>
#include <cstdint>
#include <future>
#include <optional>

namespace Editor {
class ProjectReplaceJob {
  public:
    struct Outcome {
        Alpha::Engine::Status status;
        std::vector<ProjectChange> changes;
        ProjectChangeDirection direction;
    };
    struct Progress {
        ProjectChangePhase phase;
        std::size_t done, total;
        ProjectChangeDirection direction;
    };

  private:
    std::atomic<std::uint64_t> progress_{};
    std::atomic<std::size_t> rollbackTotal_{};
    std::size_t total_{};
    ProjectChangeDirection direction_{};
    std::stop_source stop_;
    std::future<Outcome> task_;

    static void update(void* context, ProjectChangePhase phase, std::size_t done, std::size_t total) {
        auto& self = *static_cast<ProjectReplaceJob*>(context);
        if (phase == ProjectChangePhase::Rollback && !done)
            self.rollbackTotal_.store(total, std::memory_order_relaxed);
        const auto value = (std::uint64_t(phase) << 32) | done;
        self.progress_.store(value, std::memory_order_release);
    }

  public:
    ~ProjectReplaceJob() { stop_.request_stop(); }
    bool active() const { return task_.valid(); }
    bool stopping() const { return stop_.stop_requested(); }
    void cancel() { stop_.request_stop(); }
    Progress progress() const {
        const auto value = progress_.load(std::memory_order_acquire);
        const auto phase = ProjectChangePhase(value >> 32);
        const auto total = phase == ProjectChangePhase::Rollback ? rollbackTotal_.load(std::memory_order_relaxed) : total_;
        return {phase, std::size_t(value & 0xffffffffu), total, direction_};
    }
    void start(ProjectChanges::Path root, std::vector<ProjectChange> changes, ProjectChangeDirection direction) {
        total_ = changes.size();
        direction_ = direction;
        update(this, ProjectChangePhase::Verify, 0, total_);
        stop_ = {};
        task_ = std::async(std::launch::async,
            [this, root = std::move(root), changes = std::move(changes), direction, stop = stop_.get_token()]() mutable {
                auto status = ProjectChanges::commit(root, changes, direction, stop, update, this);
                return Outcome{std::move(status), std::move(changes), direction};
            });
    }
    std::optional<Outcome> collect() {
        if (!task_.valid() || task_.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return {};
        return task_.get();
    }
};
}
