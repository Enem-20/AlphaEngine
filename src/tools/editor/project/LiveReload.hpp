#pragma once
#include "FileStamp.hpp"
#include <future>
#include <map>
#include <optional>
#include <set>

namespace Editor {
// Observe source files only. Never scan build products, SDKs or shader inputs
// already managed by ShaderWatch. Each path must settle across two scans.
class LiveReload {
    using Path = std::filesystem::path;
    using Clock = std::chrono::steady_clock;
    using Stamp = std::pair<std::filesystem::file_time_type, std::uintmax_t>;

  public:
    using Files = std::map<std::string, Stamp>;
    struct Batch {
        bool code{};
        std::set<std::string> assets;
        void change(const std::string& key) {
            if (key.starts_with("src/"))
                code = true;
            else
                assets.insert(key.substr(7));
        }
    };
    struct Changes {
        Files baseline;
        Files previous;
        std::set<std::string> missing;
        bool ready{};
        Batch pending;
        void observe(Files next) {
            if (!ready) {
                ready = true;
                baseline = std::move(next);
                return;
            }
            if (next == baseline) {
                previous.clear();
                missing.clear();
                return;
            }
            Files candidates;
            for (const auto& [key, stamp] : next) {
                const auto it = baseline.find(key);
                if (it != baseline.end() && it->second == stamp) continue;
                const auto seen = previous.find(key);
                if (seen == previous.end() || seen->second != stamp)
                    candidates.emplace(key, stamp);
                else {
                    pending.change(key);
                    baseline.insert_or_assign(key, stamp);
                }
            }
            std::set<std::string> removed;
            for (auto it = baseline.begin(); it != baseline.end();) {
                if (!next.contains(it->first)) {
                    if (missing.contains(it->first)) {
                        pending.change(it->first);
                        it = baseline.erase(it);
                        continue;
                    }
                    removed.insert(it->first);
                }
                ++it;
            }
            previous = std::move(candidates);
            missing = std::move(removed);
        }
    };
    static std::optional<Files> scan(const Path& root) {
        namespace fs = std::filesystem;
        Files result;
        for (bool code : {false, true}) {
            auto base = root / (code ? "src" : "assets");
            std::error_code ec;
            if (!fs::exists(base, ec) && !ec) continue;
            if (ec || fs::is_symlink(base, ec) || ec) return {};
            for (fs::recursive_directory_iterator it(base, ec), end;; it.increment(ec)) {
                if (ec) return {};
                if (it == end) break;
                if (it->is_symlink(ec) || !it->is_regular_file(ec)) continue;
                const auto& path = it->path();
                auto ext = path.extension();
                if (code) {
                    if (ext != ".hpp" && ext != ".cpp" && ext != ".inl" && ext != ".h" && ext != ".cc") continue;
                } else if (ext != ".png" && ext != ".bmp" && ext != ".jpg" && ext != ".jpeg" && ext != ".dds" &&
                           ext != ".wav" && ext != ".ogg" && ext != ".obj" && ext != ".fbx" && ext != ".glb" &&
                           ext != ".gltf" && ext != ".json" && ext != ".fnt")
                    continue;
                const auto stamp = fileStamp(path, ec);
                if (ec) return {};
                auto size = it->file_size(ec);
                if (ec) return {};
                result.emplace(path.lexically_relative(root).generic_string(), Stamp{stamp, size});
            }
        }
        return result;
    }

  private:
    std::future<std::optional<Files>> scan_;
    Clock::time_point next_{};
    bool enabled_{}, discard_{};
    Changes changes_;

  public:
    bool enabled() const { return enabled_; }
    void toggle() {
        enabled_ = !enabled_;
        changes_ = {};
        discard_ = scan_.valid();
        next_ = {};
    }
    void poll(const Path& root) {
        if (!enabled_) return;
        if (scan_.valid()) {
            if (scan_.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return;
            auto result = scan_.get();
            if (result && !discard_) changes_.observe(std::move(*result));
            discard_ = false;
        }
        auto now = Clock::now();
        if (now < next_) return;
        next_ = now + std::chrono::milliseconds(600);
        scan_ = std::async(std::launch::async, scan, root);
    }
    Batch& pending() { return changes_.pending; }
};
} // namespace Editor
