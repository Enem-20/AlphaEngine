#pragma once
#include "EditAccess.hpp"

namespace Editor::Vcs {
inline Status checkEditAccess() {
    using Alpha::Engine::fail;
    using namespace std::chrono_literals;
    using Clock = std::chrono::steady_clock;
    std::mutex mutex;
    std::condition_variable_any release;
    EditAccess checks;
    SaveState state = SaveState::Offline;
    bool current = true, hold = false;
    std::vector<std::vector<std::string>> batches;
    std::vector<Clock::time_point> started;
    std::set<std::string> applied;
    auto query = [&](const auto& paths, std::stop_token token) -> Result<std::vector<SaveCheckout>> {
        std::unique_lock guard(mutex);
        started.push_back(Clock::now());
        batches.push_back(paths);
        std::vector<SaveCheckout> response;
        for (const auto& path : paths)
            response.push_back({path, state, {}, false,
                                state == SaveState::Blocked ? AccessReason::Checkout : AccessReason::None});
        release.wait(guard, token, [&] { return !hold; });
        return response;
    };
    auto remember = [&](const SaveCheckout& file) -> Status {
        if (file.state == SaveState::Open) {
            applied.insert(file.path);
            checks.unwatchDraft(file.path);
        }
        return {};
    };
    std::jthread worker([&](std::stop_token stop) {
        std::stop_callback cancel(stop, [&] { std::scoped_lock guard(mutex); checks.cancel(); });
        checks.run(mutex, stop, [&] { return current; }, query, remember);
    });
    std::unique_lock guard(mutex);
    auto wait = [&](auto predicate) {
        const auto deadline = Clock::now() + 4s;
        while (!predicate()) {
            if (Clock::now() >= deadline) return false;
            guard.unlock();
            std::this_thread::sleep_for(1ms);
            guard.lock();
        }
        return true;
    };
    auto idle = [&] { return !checks.busy(); };
    checks.watchDraft("closed");
    if (!wait(idle) || batches.size() != 1 || !checks.takeNotice().contains("offline"))
        return fail("Missing initial offline draft check");
    for (unsigned i = 0; i < 100; ++i) checks.watchDraft("closed");
    state = SaveState::Open;
    if (!wait([&] { return applied.contains("closed"); }) || batches.size() != 2 ||
        started[1] - started[0] < 1s || !checks.takeNotice().contains("restored"))
        return fail("Closed draft polling ignored backoff or required a visible document");
    checks.refresh();
    if (checks.busy()) return fail("An applied draft was still watched");

    // Drop a stale positive answer. Invalidation after a lost edit reply
    // must still schedule a fresh check without another access() call.
    hold = true;
    checks.watchDraft("lost");
    if (!wait([&] { return batches.size() == 3; })) return fail("Draft read did not start");
    checks.invalidate("lost");
    state = SaveState::Blocked;
    hold = false;
    release.notify_one();
    if (!wait([&] { return batches.size() >= 4 && idle(); }) || applied.contains("lost") ||
        checks.access("lost", false).reason != AccessReason::Checkout)
        return fail("Stale checkout applied an unconfirmed draft");
    state = SaveState::Open;
    checks.invalidate("lost");
    if (!wait([&] { return applied.contains("lost"); })) return fail("Draft invalidation dropped its watch");

    checks.cancel();
    batches.clear();
    applied.clear();
    state = SaveState::Offline;
    for (unsigned i = 0; i < 300; ++i) checks.watchDraft("draft" + std::to_string(i));
    if (!wait(idle) || batches.size() != 1 || batches.front().size() != 128)
        return fail("Large offline draft queue retried per file or per batch");
    state = SaveState::Open;
    checks.access("visible", true);
    if (!wait([&] { return applied.size() == 301 && idle(); }) || batches[1].front() != "visible")
        return fail("Foreground check blocked by drafts or did not wake them on reconnect");
    for (const auto& batch : batches)
        if (batch.size() > 128 || std::set(batch.begin(), batch.end()).size() != batch.size())
            return fail("Unbounded or duplicate draft checks");

    checks.refresh();
    const auto before = batches.size();
    hold = true;
    checks.watchDraft("old-workspace");
    if (!wait([&] { return batches.size() > before; })) return fail("Workspace switch fixture");
    current = hold = false;
    release.notify_one();
    if (!wait(idle) || applied.contains("old-workspace") || checks.known("old-workspace") ||
        checks.access("old-workspace", true).reason != AccessReason::Mapping)
        return fail("A background draft check crossed a workspace change");
    checks.refresh();
    if (checks.busy()) return fail("A cleared workspace retained draft watches");
    return {};
}
} // namespace Editor::Vcs
