#pragma once
#include "Repository.hpp"
#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <map>
#include <mutex>
#include <set>
#include <thread>

namespace Editor::Vcs {
// The binding mutex protects the session cache. The worker performs network
// operations without it. An invalidated request must never restore stale rights.
class EditAccess {
    using Clock = std::chrono::steady_clock;
    using Time = Clock::time_point;
    using Schedule = std::multimap<Time, std::string>;
    static constexpr auto never = Time::max();
    static constexpr std::size_t batch = 128;
    struct Entry {
        SaveCheckout file;
        Clock::time_point refresh;
        unsigned failures{};
    };
    std::map<std::string, Entry> files_;
    std::set<std::string> pending_, running_, opening_;
    // Only saved drafts have timers. A single deadline per path avoids
    // scanning a large workspace on every UI request or repeated save.
    Schedule due_;
    std::map<std::string, Schedule::iterator> watched_;
    Time nextPoll_{};
    unsigned failures_{};
    std::condition_variable_any ready_;
    std::stop_source session_;
    std::string notice_;
    bool offline_{}, suspended_{};

    static auto retry(unsigned failures) {
        return std::chrono::seconds(1u << std::min(6u, failures));
    }
    void schedule(const std::string& path, Time when) {
        auto it = watched_.find(path);
        if (it == watched_.end() || it->second->first == when) return;
        auto slot = due_.extract(it->second);
        slot.key() = when;
        it->second = due_.insert(std::move(slot));
    }
    Time nextDraft() const {
        return due_.empty() ? never : std::max(nextPoll_, due_.begin()->first);
    }
    Time next() const { return pending_.empty() ? nextDraft() : Time{}; }
    bool wait(std::unique_lock<std::mutex>& guard, std::stop_token stop) {
        while (!stop.stop_requested()) {
            const auto deadline = next();
            if (deadline <= Clock::now()) return true;
            auto wake = [&] { return next() != deadline; };
            if (deadline == never) ready_.wait(guard, stop, wake);
            else ready_.wait_until(guard, stop, deadline, wake);
        }
        return false;
    }
    std::vector<std::string> collect() {
        std::vector<std::string> paths;
        const auto now = Clock::now();
        // Serve visible rows first, reserving part of a full batch for
        // closed drafts even while the user scrolls through the project.
        const bool poll = nextDraft() <= now;
        const auto priority = poll ? batch - 16 : batch;
        while (paths.size() < batch) {
            if ((pending_.empty() || paths.size() >= priority) && nextDraft() <= now)
                paths.push_back(due_.begin()->second);
            else if (!pending_.empty())
                paths.push_back(*pending_.begin());
            else break;
            const auto& path = paths.back();
            pending_.erase(path);
            running_.insert(path);
            schedule(path, never);
        }
        if (poll) nextPoll_ = now + std::chrono::milliseconds(250);
        return paths;
    }
    void changed() {
        cancel();
        suspended_ = true;
        notice_ = "Perforce workspace changed. Refresh status before editing.";
    }
    void update(const SaveCheckout& file) {
        auto& entry = files_[file.path];
        if (file.state == SaveState::Offline) {
            // Only a positive response can revoke a confirmed checkout.
            if (entry.file.state == SaveState::Open)
                entry.file.message = "Perforce offline. Confirmed checkout in this session.";
            else
                entry.file = file;
            entry.refresh = Clock::now() + retry(entry.failures++);
            if (!offline_) notice_ = "Perforce offline. Local saving is available. Retrying automatically.";
            offline_ = true;
            schedule(file.path, {});
            return;
        }
        if (offline_ && (file.state != SaveState::Blocked || file.reason != AccessReason::None)) {
            offline_ = false;
            notice_ = "Perforce connection restored.";
        }
        entry = {file, Clock::now() + std::chrono::seconds(30)};
        schedule(file.path, entry.refresh);
    }
    void error(const std::string& path, const std::string& message, bool retryRead) {
        auto it = files_.find(path);
        if ((!retryRead || !failures_) && (it == files_.end() || it->second.file.message != message))
            notice_ = message;
        update({path, SaveState::Blocked, message});
        if (retryRead) schedule(path, {});
    }
    void connected() {
        if (!failures_) return;
        failures_ = 0;
        nextPoll_ = {};
        ready_.notify_one();
    }

  public:
    std::filesystem::path root;
    void cancel() {
        session_.request_stop();
        session_ = std::stop_source{};
        pending_.clear();
        running_.clear();
        opening_.clear();
        watched_.clear();
        due_.clear();
        nextPoll_ = {};
        failures_ = 0;
        files_.clear();
        notice_.clear();
        offline_ = suspended_ = false;
        ready_.notify_one();
    }
    bool claim(const std::string& path) { return opening_.insert(path).second; }
    bool opening(const std::string& path) const { return opening_.contains(path); }
    void release(const std::string& path) { opening_.erase(path); }
    void watchDraft(const std::string& path) {
        if (path.empty() || suspended_ || watched_.contains(path)) return;
        watched_.emplace(path, due_.emplace(Time{}, path));
        ready_.notify_one();
    }
    void unwatchDraft(const std::string& path) {
        if (auto it = watched_.find(path); it != watched_.end()) {
            due_.erase(it->second);
            watched_.erase(it);
            running_.erase(path);
            ready_.notify_one();
        }
    }
    void invalidate(const std::string& path) {
        pending_.erase(path);
        running_.erase(path);
        files_.erase(path);
        schedule(path, {});
        ready_.notify_one();
    }
    void opened(const std::string& path) {
        invalidate(path);
        update({path, SaveState::Open, {}});
        connected();
        // Verify the manual checkout on the next visit. A network error
        // during that check must leave the server-confirmed right intact.
        files_.at(path).refresh = {};
    }
    void refresh() {
        suspended_ = false;
        for (auto& [path, entry] : files_) entry.refresh = {};
        nextPoll_ = {};
        failures_ = 0;
        for (const auto& [path, slot] : watched_) {
            running_.erase(path);
            schedule(path, {});
        }
        ready_.notify_one();
    }
    auto token() const { return session_.get_token(); }
    bool busy() const { return !running_.empty() || next() <= Clock::now(); }
    std::string takeNotice() { return std::exchange(notice_, {}); }
    bool known(const std::string& path) const {
        return files_.contains(path) || running_.contains(path) || pending_.contains(path) || watched_.contains(path);
    }
    SaveCheckout access(const std::string& path, bool request) {
        if (suspended_)
            return {path, SaveState::Blocked, "Perforce workspace changed. Refresh status before editing.", false,
                    AccessReason::Mapping};
        auto it = files_.find(path);
        if (request && (it == files_.end() || it->second.refresh <= Clock::now()) && !running_.contains(path) &&
            pending_.insert(path).second)
            ready_.notify_one();
        if (it == files_.end()) return {path, SaveState::Checking, "Checking Perforce access..."};
        return it->second.file;
    }
    void run(std::mutex& mutex, std::stop_token stop, auto current, auto execute, auto remember) {
        std::unique_lock guard(mutex);
        while (wait(guard, stop)) {
            // Coalesce one frame of visible tree rows before issuing fstat.
            ready_.wait_for(guard, stop, std::chrono::milliseconds(25), [&] { return pending_.size() >= batch; });
            if (stop.stop_requested()) return;
            if (next() > Clock::now()) continue;
            if (!current()) {
                changed();
                continue;
            }
            const auto token = session_.get_token();
            auto paths = collect();
            guard.unlock();
            auto result = execute(paths, token);
            guard.lock();
            if (stop.stop_requested()) return;
            if (token.stop_requested()) continue;
            if (!current()) {
                changed();
                continue;
            }
            bool failed = false, confirmed = false;
            for (const auto& path : paths) {
                if (!running_.erase(path)) continue;
                if (!result) {
                    error(path, result.error(), true);
                    failed = true;
                    continue;
                }
                auto it = std::ranges::find(*result, path, &SaveCheckout::path);
                if (it == result->end()) {
                    error(path, "Perforce file status incomplete. Refresh status.", true);
                    failed = true;
                    continue;
                }
                if (it->state == SaveState::Offline) failed = true;
                else if (it->state != SaveState::Blocked || it->reason != AccessReason::None) confirmed = true;
                if (auto status = remember(*it); !status) {
                    error(path, status.error(), false);
                    continue;
                }
                update(*it);
            }
            // One outage backs off the entire draft queue. A successful
            // foreground probe can wake it before the next retry is due.
            if (failed) nextPoll_ = Clock::now() + retry(failures_++);
            else if (confirmed) connected();
        }
    }
};
} // namespace Editor::Vcs
