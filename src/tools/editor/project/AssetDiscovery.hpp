#pragma once

#include "AssetFingerprintCache.hpp"
#include "AssetRegistry.hpp"
#include "AssetWatch.hpp"
#include <set>

namespace Editor {
class AssetDiscovery {
    using Path = std::filesystem::path;
    using Status = Alpha::Engine::Status;
    using Moves = std::vector<std::pair<Path, Path>>;
    using Files = std::map<Path, AssetFingerprint>;
    using Matches = std::map<Path, Path>;
    AssetFingerprintCache cache_;
    Files files_;
    std::set<Path> unmatched_;
    Matches matches_;

    void match(const Path& from, const Path& to) {
        matches_.emplace(from, to);
        unmatched_.erase(to);
    }
    void native(const AssetRegistry& registry) {
        std::map<std::string_view, const Path*> ids;
        auto index = [](auto& map, const auto& key, const Path& path) {
            if (key.empty()) return;
            auto [entry, added] = map.emplace(key, &path);
            if (!added) entry->second = nullptr;
        };
        for (const auto& [path, file] : files_) index(ids, file.identity, path);
        std::map<std::string_view, const Path*> old;
        for (const auto& [path, guid] : registry.entries())
            if (auto* cached = cache_.find(guid); cached && cached->digest == registry.digest(guid))
                index(old, cached->identity, path);
        for (const auto& [key, from] : old) {
            auto found = ids.find(key);
            if (!from || found == ids.end() || !found->second) continue;
            const auto& to = *found->second;
            if (*from == to || key.starts_with('+') || registry.digest(registry.id(*from)) == files_.at(to).digest)
                match(*from, to);
        }
    }

    Status byContent(const AssetRegistry& registry) {
        using namespace Alpha::Engine;
        using Group = std::pair<std::string, Path>;
        std::map<Group, std::vector<Path>> missing, added;
        for (const auto& [path, guid] : registry.entries())
            if (!matches_.contains(path))
                missing[{registry.digest(guid), path.extension()}].push_back(path);
        for (const auto& path : unmatched_)
            added[{files_.at(path).digest, path.extension()}].push_back(path);
        for (const auto& [key, sources] : missing) {
            if (key.first.empty()) {
                for (const auto& [target, paths] : added)
                    if (target.second == key.second)
                        return fail("No fingerprint for " + sources.front().generic_string() +
                                    ". Restore its original path and refresh the asset index first.");
                continue;
            }
            auto it = added.find(key);
            if (it == added.end()) continue;
            if (sources.size() != 1 || it->second.size() != 1)
                return fail("Ambiguous asset move: " + sources.front().generic_string() +
                            ". Restore duplicate files and move one at a time.");
            match(sources.front(), it->second.front());
        }
        return {};
    }
public:
    Status scan(AssetRegistry& registry, Moves& moves, AssetWatch* watch = nullptr) {
        using namespace Alpha::Engine;
        cache_.load(registry.root());
        auto inspect = [&](const Path& path) -> Status {
            auto guid = registry.id(path);
            auto* previous = guid.empty() ? nullptr : cache_.find(guid);
            auto file = AssetFingerprint::read(path, previous);
            if (!file) return fail(path.generic_string() + ": " + file.error());
            files_.emplace(path, std::move(*file));
            unmatched_.insert(path);
            return {};
        };
        if (watch) watch->reset();
        if (auto status = registry.discover(inspect, [&](const Path& folder) {
            if (watch) watch->track(folder);
        }); !status) return status;
        native(registry);
        for (const auto& [path, guid] : registry.entries())
            if (!matches_.contains(path) && unmatched_.contains(path)) match(path, path);
        if (auto status = byContent(registry); !status) return status;
        for (const auto& [from, to] : matches_) {
            auto id = registry.id(from);
            const auto& file = files_.at(to);
            registry.setDigest(id, file.digest);
            if (from != to) moves.emplace_back(from, to);
        }
        return {};
    }
    Status finish(AssetRegistry& registry, AssetFingerprintCache& next) const {
        for (const auto& path : unmatched_) {
            if (auto status = registry.add(path); !status) return status;
            registry.setDigest(registry.id(path), files_.at(path).digest);
        }
        for (const auto& [path, guid] : registry.entries()) {
            if (auto it = files_.find(path); it != files_.end()) next.put(guid, it->second);
            else if (auto* previous = cache_.find(guid)) next.put(guid, *previous);
        }
        return {};
    }
};
}
