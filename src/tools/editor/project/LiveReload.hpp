#pragma once
#include <Alpha/Engine/Authoring/AssetInput.hpp>
#include <Alpha/Engine/Authoring/AssetPaths.hpp>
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
    struct Stamp {
        std::filesystem::file_time_type time{};
        std::uintmax_t bytes{};
        bool dependency{};
        bool operator==(const Stamp&) const = default;
    };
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
    static bool imported(std::string_view key) {
        return key == "import.settings.json" || key.starts_with("imports/") ||
               key.starts_with("animation-sources/") || key.starts_with("assets/animations/") ||
               key.starts_with("assets/models/");
    }
    static std::set<std::string> dependencies(const Path& root, const Path& build) {
        using namespace Alpha::Engine::Authoring;
        std::set<std::string> result;
        if (build.empty()) return result;
        const auto manifest = build / "scene-code/import/dependencies.txt";
        auto local = assetDependency(root, relative(root, manifest), false);
        std::error_code ec;
        if (!local || *local != manifest || std::filesystem::hard_link_count(*local, ec) != 1 || ec)
            return result;
        auto bytes = assetBytes(*local, 16u << 20);
        if (!bytes) return result;
        // Match names against the regular files discovered by the normal
        // project walk. Never open, resolve or stat paths from this list.
        std::string_view lines = *bytes;
        while (!lines.empty()) {
            auto end = lines.find('\n');
            auto key = lines.substr(0, end);
            lines.remove_prefix(end == lines.npos ? lines.size() : end + 1);
            if (key.ends_with('\r')) key.remove_suffix(1);
            if (key.starts_with("assets/") && !imported(key)) result.emplace(key);
        }
        return result;
    }
    static bool watches(const Path& path, std::string_view key) {
        if (imported(key)) return true;
        if (key.starts_with("src/") || key.starts_with("include/"))
            return script(key) || key.ends_with(".ecs.json") || lspLanguage(path) == LspLanguage::Cpp;
        if (!key.starts_with("assets/")) return false;
        const auto ext = path.extension();
        return ext == ".png" || ext == ".bmp" || ext == ".jpg" || ext == ".jpeg" || ext == ".dds" ||
               ext == ".wav" || ext == ".ogg" || ext == ".obj" || ext == ".fbx" || ext == ".glb" ||
               ext == ".gltf" || ext == ".json" || ext == ".fnt";
    }

  public:
    using Files = std::map<std::string, Stamp>;
    struct Batch {
        bool code{}, imports{};
        std::set<std::string> sources;
        std::set<std::string> assets;
        bool requiresModuleBuild() const {
            if (imports) return true;
            for (const auto& source : sources)
                if (panel(source)) return true;
            for (const auto& asset : assets)
                if (Alpha::Engine::Authoring::splineSource(asset)) return true;
            return false;
        }
        void change(const std::string& key, bool dependency = false) {
            if (dependency || imported(key)) {
                imports = true;
                code = true; // A changed model may add or remove generated animation systems.
            }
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
                if (it != baseline.end() && it->second.time == stamp.time && it->second.bytes == stamp.bytes) {
                    // A rebuild may change the role of an unchanged texture or model.
                    it->second.dependency = stamp.dependency;
                    continue;
                }
                const auto seen = previous.find(key);
                if (seen == previous.end() || seen->second != stamp)
                    candidates.emplace(key, stamp);
                else {
                    pending.change(key, stamp.dependency);
                    baseline.insert_or_assign(key, stamp);
                }
            }
            std::set<std::string> removed;
            for (auto it = baseline.begin(); it != baseline.end();) {
                if (!next.contains(it->first)) {
                    if (missing.contains(it->first)) {
                        pending.change(it->first, it->second.dependency);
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
    static std::optional<Files> scan(const Path& root, const Path& build = {}) {
        namespace fs = std::filesystem;
        std::error_code ec;
        if (!fs::is_directory(fs::symlink_status(root, ec))) return {};
        const auto inputs = dependencies(root, build);
        Files result;
        auto record = [&](const Path& path, std::error_code& ec) {
            auto key = relative(root, path);
            const bool dependency = inputs.contains(key);
            if (!dependency && !watches(path, key)) return;
            const auto stamp = fileStamp(path, ec);
            if (ec) return;
            auto size = fs::file_size(path, ec);
            if (!ec) result.emplace(std::move(key), Stamp{stamp, size, dependency});
        };
        const auto settings = root / "import.settings.json";
        const auto config = fs::symlink_status(settings, ec);
        if (fs::is_regular_file(config)) record(settings, ec);
        if (ec && config.type() != fs::file_type::not_found) return {};
        for (auto folder : {"src", "include", "assets", "imports", "animation-sources"}) {
            auto base = root / folder;
            const auto status = fs::symlink_status(base, ec);
            if (status.type() == fs::file_type::not_found || fs::is_symlink(status)) continue;
            if (ec || !fs::is_directory(status)) return {};
            for (fs::recursive_directory_iterator it(base, ec), end;; it.increment(ec)) {
                if (ec) return {};
                if (it == end) break;
                const auto entry = it->symlink_status(ec);
                if (ec) return {};
                if (!fs::is_regular_file(entry)) continue;
                record(it->path(), ec);
                if (ec) return {};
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
        auto key = relative(root, path);
        const auto previous = changes_.baseline.find(key);
        const bool dependency = previous != changes_.baseline.end() && previous->second.dependency;
        if (!dependency && !watches(path, key)) return;
        auto local = Alpha::Engine::Authoring::assetDependency(root, key, false);
        if (!local || *local != path) return;
        std::error_code ec;
        const auto stamp = fileStamp(path, ec);
        if (ec) return;
        const auto size = std::filesystem::file_size(path, ec);
        if (ec) return;
        changes_.pending.change(key, dependency);
        changes_.previous.erase(key);
        changes_.missing.erase(key);
        changes_.baseline.insert_or_assign(key, Stamp{stamp, size, dependency});
        discard_ = scan_.valid();
    }
    void toggle() {
        enabled_ = !enabled_;
        changes_ = {};
        discard_ = scan_.valid();
        next_ = {};
    }
    void poll(const Path& root, const Path& build = {}) {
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
        scan_ = std::async(std::launch::async, scan, root, build);
    }
    Batch& pending() { return changes_.pending; }
};
} // namespace Editor
