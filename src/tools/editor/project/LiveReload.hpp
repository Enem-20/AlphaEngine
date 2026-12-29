#pragma once
#include "FileStamp.hpp"
#include "LspServers.hpp"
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
    static std::string relative(const Path& root, const Path& path) {
        const auto name = path.lexically_relative(root).generic_u8string();
        return {name.begin(), name.end()};
    }
    static bool script(std::string_view key) {
        if (key == "src/ui.lua") return true;
        if (key.starts_with("src/ui/")) return key.ends_with(".lua") || key.ends_with(".json");
        return key.starts_with("src/scripts/lua/") && key.ends_with(".lua");
    }
    static bool panel(std::string_view key) {
        return key.starts_with("assets/ui/") && (key.ends_with(".ui.json") || key.ends_with(".style.json"));
    }
    static bool watches(const Path& path, std::string_view key) {
        if (key.starts_with("src/") || key.starts_with("include/"))
            return script(key) || lspLanguage(path) == LspLanguage::Cpp;
        if (!key.starts_with("assets/")) return false;
        const auto ext = path.extension();
        return ext == ".png" || ext == ".bmp" || ext == ".jpg" || ext == ".jpeg" || ext == ".dds" ||
               ext == ".wav" || ext == ".ogg" || ext == ".obj" || ext == ".fbx" || ext == ".glb" ||
               ext == ".gltf" || ext == ".json" || ext == ".fnt";
    }

  public:
    using Files = std::map<std::string, Stamp>;
    struct Batch {
        bool code{};
        std::set<std::string> sources;
        std::set<std::string> assets;
        void change(const std::string& key) {
            if (script(key) || panel(key))
                sources.insert(key);
            else if (key.starts_with("src/") || key.starts_with("include/"))
                code = true;
            if (key.starts_with("assets/"))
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
        for (auto folder : {"src", "include", "assets"}) {
            auto base = root / folder;
            std::error_code ec;
            if (!fs::exists(base, ec) && !ec) continue;
            if (ec || fs::is_symlink(base, ec) || ec) return {};
            for (fs::recursive_directory_iterator it(base, ec), end;; it.increment(ec)) {
                if (ec) return {};
                if (it == end) break;
                if (it->is_symlink(ec) || !it->is_regular_file(ec)) continue;
                const auto& path = it->path();
                auto key = relative(root, path);
                if (!watches(path, key)) continue;
                const auto stamp = fileStamp(path, ec);
                if (ec) return {};
                auto size = it->file_size(ec);
                if (ec) return {};
                result.emplace(std::move(key), Stamp{stamp, size});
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
    // An editor save already completed its atomic write. Consume it immediately
    // and ignore a directory snapshot that may still reflect the old version.
    void saved(const Path& root, const Path& path) {
        if (!enabled_) return;
        auto key = relative(root, path.lexically_normal());
        if (!watches(path, key)) return;
        std::error_code ec;
        if (std::filesystem::is_symlink(path, ec) || ec) return;
        const auto stamp = fileStamp(path, ec);
        if (ec) return;
        const auto size = std::filesystem::file_size(path, ec);
        if (ec) return;
        changes_.pending.change(key);
        changes_.previous.erase(key);
        changes_.missing.erase(key);
        changes_.baseline.insert_or_assign(key, Stamp{stamp, size});
        discard_ = scan_.valid();
    }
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
