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
// The binding mutex protects the session cache. The worker only reads
// metadata. An invalidated request must never restore stale edit rights.
class EditAccess {
    using Clock = std::chrono::steady_clock;
    struct Entry {
        SaveCheckout file;
        Clock::time_point refresh;
        unsigned failures{};
    };
    std::map<std::string, Entry> files_;
    std::set<std::string> pending_, running_;
    std::condition_variable_any ready_;
    std::stop_source session_;
    std::string notice_;
    bool offline_{}, suspended_{};

    void changed() {
        cancel();
        suspended_ = true;
        notice_ = "Perforce workspace changed. Refresh status before editing.";
    }
    void update(const SaveCheckout& file) {
        auto& entry = files_[file.path];
        if (file.state == SaveState::Offline) {
            // Only a positive response can revoke a confirmed checkout.
            // Retry on demand, including when the visible editor polls access.
            if (entry.file.state == SaveState::Open)
                entry.file.message = "Perforce offline. Confirmed checkout in this session.";
            else
                entry.file = file;
            entry.refresh = Clock::now() + std::chrono::seconds(1u << std::min(6u, entry.failures++));
            if (!offline_) notice_ = "Perforce offline. Only confirmed checkouts remain editable. Retrying automatically.";
            offline_ = true;
            return;
        }
        if (offline_ && (file.state != SaveState::Blocked || file.reason != AccessReason::None)) {
            offline_ = false;
            notice_ = "Perforce connection restored.";
        }
        entry = {file, Clock::now() + std::chrono::seconds(30)};
    }

  public:
    std::filesystem::path root;
    void cancel() {
        session_.request_stop();
        session_ = std::stop_source{};
        pending_.clear();
        running_.clear();
        files_.clear();
        notice_.clear();
        offline_ = suspended_ = false;
    }
    void invalidate(const std::string& path) {
        pending_.erase(path);
        running_.erase(path);
        files_.erase(path);
    }
    void opened(const std::string& path) {
        invalidate(path);
        update({path, SaveState::Open});
        // Verify the manual checkout on the next visit. A network error
        // during that check must leave the server-confirmed right intact.
        files_.at(path).refresh = {};
    }
    void refresh() {
        suspended_ = false;
        for (auto& [path, entry] : files_) entry.refresh = {};
    }
    auto token() const { return session_.get_token(); }
    bool busy() const { return !pending_.empty() || !running_.empty(); }
    std::string takeNotice() { return std::exchange(notice_, {}); }
    bool known(const std::string& path) const {
        return files_.contains(path) || running_.contains(path) || pending_.contains(path);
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
        while (ready_.wait(guard, stop, [&] { return !pending_.empty(); })) {
            if (stop.stop_requested()) return;
            // Coalesce one frame of visible tree rows before issuing fstat.
            ready_.wait_for(guard, stop, std::chrono::milliseconds(25), [&] { return pending_.size() >= 128; });
            if (stop.stop_requested()) return;
            if (pending_.empty()) continue;
            if (!current()) {
                changed();
                continue;
            }
            const auto token = session_.get_token();
            std::vector<std::string> paths;
            while (!pending_.empty() && paths.size() < 128) {
                paths.push_back(*pending_.begin());
                running_.insert(pending_.extract(pending_.begin()));
            }
            guard.unlock();
            auto result = execute(paths, token);
            guard.lock();
            if (stop.stop_requested()) return;
            if (token.stop_requested()) continue;
            if (!current()) {
                changed();
                continue;
            }
            for (const auto& path : paths) {
                if (!running_.erase(path)) continue;
                if (!result) {
                    update({path, SaveState::Blocked, result.error()});
                    notice_ = result.error();
                    continue;
                }
                auto it = std::ranges::find(*result, path, &SaveCheckout::path);
                if (it == result->end()) {
                    update({path, SaveState::Blocked, "Perforce file status incomplete. Refresh status."});
                    notice_ = "Perforce file status incomplete. Refresh status.";
                    continue;
                }
                if (auto status = remember(*it); !status) {
                    update({path, SaveState::Blocked, status.error()});
                    notice_ = status.error();
                    continue;
                }
                update(*it);
            }
        }
    }
};
} // namespace Editor::Vcs
