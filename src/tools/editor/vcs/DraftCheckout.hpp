#pragma once

#include "AccessHint.hpp"
#include "FileReview.hpp"
#include <algorithm>
#include <chrono>
#include <cstdint>

namespace Editor::Vcs {
// Group a burst of applied drafts into a single status read. Only a probe
// started after the transfer can acknowledge it. Cancellation leaves it due.
class DraftRefresh {
    using Clock = std::chrono::steady_clock;
    std::uint64_t seen_, read_;
    Clock::time_point due_{};
    std::optional<std::uint64_t> pending_;

  public:
    explicit DraftRefresh(std::uint64_t revision) : seen_(revision), read_(revision) {}
    bool due(std::uint64_t revision, bool running, Clock::time_point now = Clock::now()) {
        if (!running) pending_.reset();
        if (revision != seen_) {
            seen_ = revision;
            due_ = now + std::chrono::milliseconds(400);
        }
        return !running && read_ != seen_ && now >= due_;
    }
    void started() { pending_ = seen_; }
    bool finished() {
        if (!pending_) return false;
        read_ = *pending_;
        pending_.reset();
        return true;
    }
};

// A draft review owns its selection independently of Changes. A probe may
// shrink the set of eligible paths, but must never add newly saved drafts.
struct DraftCheckout {
    FileReview::Paths paths;
    std::stop_token session;
    std::uint64_t revision{};

    static std::string_view blocked(const SaveCheckout& file) {
        if (file.syncing) return AccessHint::title(file);
        if (file.state != SaveState::Draft || !file.localSave) return "Unavailable";
        if (AccessHint::canCheckout(file)) return {};
        if (file.added) return "Added";
        switch (file.reason) {
        case AccessReason::Pending: return "Conflict";
        case AccessReason::Locked: return "Locked";
        case AccessReason::Outdated: return "Sync first";
        case AccessReason::Mapping: return "Unmapped";
        default: return "Unavailable";
        }
    }
    Result<Request> prepare(const Snapshot& repo, auto&& access) const {
        using Alpha::Engine::fail;
        if (session.stop_requested()) return fail("Perforce workspace changed. Review drafts again.");
        FileReview::Paths ready;
        for (const auto& path : paths)
            if (blocked(access(path)).empty()) ready.insert(path);
        for (const auto& item : repo.changes) {
            if (item.staged || item.locked || item.status != "edit" || !item.changelist.empty() || !item.from.empty())
                ready.erase(item.path);
            if (!item.from.empty()) ready.erase(item.from);
        }
        if (ready.empty()) return fail("No drafts available for manual checkout. Check progress and conflicts in Drafts.");
        auto request = FileReview::prepare(repo, ready, FileAction::Checkout);
        if (request) std::ranges::sort(request->selected, {}, &Change::path);
        return request;
    }
    Status check(const Request& request, std::uint64_t current, auto&& access) const {
        using Alpha::Engine::fail;
        if (session.stop_requested() || current != revision)
            return fail("Drafts or workspace changed. Cancel and review drafts again.");
        for (const auto& item : request.selected)
            if (!paths.contains(item.path) || !blocked(access(item.path)).empty())
                return fail("Checkout unavailable. Cancel and review " + item.path);
        return {};
    }
};
} // namespace Editor::Vcs
