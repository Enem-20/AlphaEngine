#pragma once

#include "ComponentPatch.hpp"
#include <optional>

namespace Editor {
class ComponentHistory {
    using Path = std::filesystem::path;
    using Direction = ProjectChangeDirection;
    using Status = Alpha::Engine::Status;
    std::vector<ComponentPatch> history_;
    std::size_t head_{};
    std::optional<ComponentPatch> next_;
    enum class Action { Idle, Apply, Undo, Redo } action_{};
    static constexpr std::size_t limit = 12;

  public:
    bool busy() const { return action_ != Action::Idle; }
    bool undoable() const { return head_ != 0; }
    bool redoable() const { return head_ < history_.size(); }
    Direction direction() const { return action_ == Action::Undo ? Direction::Undo : Direction::Replace; }
    const ComponentPatch& pending() const {
        if (next_) return *next_;
        return history_[head_ - (action_ == Action::Undo)];
    }
    Status begin(const Path& root, const Path& file, const Path& target, bool redo, auto&& prepare) {
        using Alpha::Engine::fail;
        if (busy()) return fail("Another component change is running");
        if (!file.empty()) {
            auto plan = ComponentPatch::plan(root, file, target);
            if (!plan) return fail(plan.error());
            next_ = std::move(*plan);
            action_ = Action::Apply;
        } else {
            if (redo ? !redoable() : !undoable()) return fail("No component change to restore");
            action_ = redo ? Action::Redo : Action::Undo;
        }
        auto status = prepare(pending(), direction());
        if (status && !next_) status = pending().checkReferences(root, direction());
        if (status) status = ProjectChanges::commit(root, pending().files, direction());
        if (!status) {
            action_ = Action::Idle;
            next_.reset();
        }
        return status;
    }
    Status rollback(const Path& root) {
        if (!busy()) return {};
        auto status = ProjectChanges::commit(root, pending().files,
            direction() == Direction::Undo ? Direction::Replace : Direction::Undo);
        if (!status) accept();
        else {
            action_ = Action::Idle;
            next_.reset();
        }
        return status;
    }
    void accept() {
        if (next_) {
            history_.resize(head_);
            if (history_.size() == limit) history_.erase(history_.begin());
            history_.push_back(std::move(*next_));
            next_.reset();
            head_ = history_.size();
        } else if (action_ == Action::Undo) --head_;
        else if (action_ == Action::Redo) ++head_;
        action_ = Action::Idle;
    }
};
}
