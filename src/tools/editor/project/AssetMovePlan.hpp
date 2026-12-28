#pragma once
#include "AssetDiscovery.hpp"
#include "AssetRelinker.hpp"
#include "FileMoves.hpp"
#include "ProjectFileIndex.hpp"
#include <Alpha/Engine/Authoring/AssetPaths.hpp>
#include <Alpha/Engine/Authoring/SceneFiles.hpp>

namespace Editor {
class AssetMovePlan {
    using Path = std::filesystem::path;
    using Text = std::string_view;
    Path root_;
    std::vector<FileMoves::Entry> entries_;
    std::optional<AssetRelinker> links_;
    std::vector<ProjectChange> edits_;
    std::size_t external_{};
    std::map<Path, Path> observed_;
    AssetFingerprintCache fingerprints_;
    std::map<Path, std::string> refreshed_;
    std::map<Path, Path> destinations_;
    std::vector<std::string> observedIds_;

    Path destination(const Path& path) const {
        if (!external_) return FileMoves::destination(entries_, path);
        auto found = destinations_.find(path);
        return found == destinations_.end() ? path : found->second;
    }

    std::string name(const Path& path) const {
        auto key = path.lexically_relative(root_).generic_u8string();
        return {key.begin(), key.end()};
    }

    static bool allowed(Text from, Text to) {
        using namespace Alpha::Engine::Authoring;
        if (from == to) return true;
        if (fixed(from) || fixed(to) || to.contains("..") || to.contains(';')) return false;
        for (Text folder : {"assets/", "src/ui/", "src/scripts/lua/"})
            if (from.starts_with(folder) != to.starts_with(folder)) return false;
        for (Text suffix : {".origin.json", ".style.json", ".sprite.json", ".ui.json"})
            if (from.ends_with(suffix) != to.ends_with(suffix)) return false;
        if (from.ends_with(".origin.json"))
            return to.starts_with("assets/origins/") && originName(to.substr(15));
        if (from.ends_with(".style.json")) return to.starts_with("assets/ui/styles/");
        if (from.ends_with(".sprite.json")) return to.starts_with("assets/materials/sprites/");
        if (from.ends_with(".mat") && from.starts_with("assets/materials/"))
            return materialPath(to.substr(7)) &&
                   from.starts_with("assets/materials/sprites/") == to.starts_with("assets/materials/sprites/");
        if (from.starts_with("assets/models/") && modelPath(from.substr(7))) return modelPath(to.substr(7));
        if (from.starts_with("assets/scenes/") && from.ends_with(".json"))
            return SceneFiles::valid(std::string(to.substr(7)));
        if (from.starts_with("assets/shaders/") && !to.starts_with("assets/shaders/")) return false;
        return true;
    }

    static Path partner(const Path& path) {
        auto value = path.generic_u8string();
        if (value.ends_with(u8".sprite.json")) return Path(value.substr(0, value.size() - 12) + u8".mat");
        if (value.ends_with(u8".mat")) return Path(value.substr(0, value.size() - 4) + u8".sprite.json");
        return {};
    }

    static Status import(AssetRegistry& next, const Path& from, const Path& to) {
        namespace fs = std::filesystem;
        std::error_code ec;
        auto kind = fs::symlink_status(from, ec);
        if (ec) return fail(ec.message());
        if (fs::is_regular_file(kind)) return next.add(to);
        if (!fs::is_directory(kind)) return fail("Expected regular assets");
        for (fs::recursive_directory_iterator it(from, ec), end; !ec && it != end; it.increment(ec)) {
            auto entry = it->symlink_status(ec);
            if (ec) break;
            if (fs::is_regular_file(entry))
                if (auto status = next.add(to / it->path().lexically_relative(from)); !status) return status;
        }
        if (ec) return fail(ec.message());
        return {};
    }

    void includeMovedFolders(AssetRelinker::Moves& names) const {
        std::map<Path, Path> candidates;
        for (const auto& [to, from] : observed_) {
            auto source = from, target = to;
            while (source != target && source.filename() == target.filename()) {
                source = source.parent_path();
                target = target.parent_path();
                if (source == root_ || target == root_ || source == target) break;
                auto [entry, added] = candidates.try_emplace(source, target);
                if (!added && entry->second != target) entry->second.clear();
            }
        }
        for (const auto& [source, target] : candidates) {
            std::error_code ec;
            if (target.empty() || std::filesystem::exists(source, ec) || ec) continue;
            auto it = destinations_.lower_bound(source);
            bool consistent = true;
            for (; it != destinations_.end(); ++it) {
                auto relative = it->first.lexically_relative(source);
                if (relative.empty() || *relative.begin() == "..") break;
                if (it->second == target / relative) continue;
                consistent = false;
                break;
            }
            if (consistent) names.emplace_back(name(source), name(target));
        }
    }

    Status plan(AssetRegistry& next) {
        std::vector<FileMoves::Entry> assets;
        AssetRelinker::Moves names;
        const auto count = entries_.size();
        for (std::size_t i = 0; i < count; ++i) {
            const auto [from, to] = entries_[i];
            const auto old = name(from);
            if (fixed(old) || fixed(name(to))) return fail("Reserved project path: " + old);
            if (!AssetRegistry::managed(from.lexically_relative(root_))) {
                if (AssetRegistry::managed(to.lexically_relative(root_)))
                    if (auto status = import(next, from, to); !status) return status;
                continue;
            }
            if (!AssetRegistry::managed(to.lexically_relative(root_))) return fail("Keep assets in their project folders");
            assets.emplace_back(from, to);
            if (next.id(from).empty()) names.emplace_back(old, name(to));
            if (!old.starts_with("assets/materials/sprites/")) continue;
            auto other = partner(from);
            if (other.empty() || next.id(other).empty()) continue;
            auto target = partner(to);
            if (target.empty()) return fail("Cannot split a sprite from its material");
            auto placed = destination(other);
            if (placed == other) {
                entries_.emplace_back(other, target);
                if (external_) destinations_.emplace(other, target);
                assets.emplace_back(other, target);
            } else if (placed != target) return fail("Conflicting sprite destinations");
        }
        if (assets.empty()) return {};
        const auto before = next.entries();
        if (auto status = next.move(assets); !status) return status;
        for (const auto& [path, guid] : before) {
            auto dest = next.resolve(guid);
            auto from = name(path), to = name(dest);
            if (dest != path && (path.extension() != dest.extension() || !allowed(from, to)))
                return fail("Invalid location or extension for " + from + ": " + to);
            names.emplace_back(std::move(from), std::move(to));
        }
        if (external_) includeMovedFolders(names);
        links_.emplace(names);
        return {};
    }

    Status references(AssetRegistry& next) {
        ProjectFileIndex index;
        index.projectSourcesOnly();
        if (auto status = index.update(root_, {}); !status) return status;
        Status result;
        index.each([&](const ProjectFileIndex::Entry& entry) {
            auto observed = observed_.find(entry.path);
            const auto& original = observed == observed_.end() ? entry.path : observed->second;
            const auto file = name(original);
            if (!AssetRelinker::supported(file)) return true;
            auto text = Alpha::Engine::readDocumentFile(entry.path);
            if (!text) result = fail("Cannot inspect " + file + ": " + text.error());
            else if (!text->empty()) {
                auto rewritten = links_->rewriteChanged(file, *text);
                if (!rewritten) result = fail(rewritten.error());
                else if (*rewritten) {
                    auto target = destination(original);
                    auto id = next.id(target);
                    if (!id.empty()) {
                        next.setDigest(id, AssetFingerprint::hash(**rewritten));
                        refreshed_.emplace(std::move(target), std::move(id));
                    }
                    edits_.push_back({original, std::move(*text), std::move(**rewritten)});
                }
            }
            return bool(result);
        });
        return result;
    }
    Status finalize(AssetRegistry& next) {
        if (links_)
            if (auto status = references(next); !status) return status;
        if (auto change = next.change()) edits_.push_back(std::move(*change));
        return {};
    }

public:
    static bool fixed(Text path) {
        return path == "asset-guids.json" || path == "assets" || path == "assets/scenes.json" ||
               path == "assets/dialogue.json" || path == "src" || path == "src/scripts" ||
               path == "src/scripts/lua" || path == "src/ui" || path == "src/ui.lua";
    }

    Status prepare(const Path& root, FileMoves::Batch moves) {
        *this = {};
        root_ = root;
        entries_.assign(moves.begin(), moves.end());
        AssetRegistry next;
        if (auto status = next.open(root_); !status) return status;
        AssetDiscovery discovery;
        std::vector<FileMoves::Entry> external;
        if (auto status = discovery.scan(next, external); !status) return status;
        if (!external.empty()) return fail("Refresh Files before moving assets changed outside the editor");
        if (auto status = discovery.finish(next, fingerprints_); !status) return status;
        if (auto status = plan(next); !status) return status;
        return finalize(next);
    }

    Status inspect(const Path& root, AssetRegistry& next, std::span<const Path> deleted = {}, AssetWatch* watch = nullptr) {
        *this = {};
        if (auto status = next.open(root); !status) return status;
        root_ = next.root();
        for (const auto& file : deleted)
            if (AssetRegistry::managed(file.lexically_relative(root_)))
                if (auto status = next.erase(file); !status) return status;
        AssetDiscovery discovery;
        if (auto status = discovery.scan(next, entries_, watch); !status) return status;
        external_ = entries_.size();
        for (const auto& [from, to] : entries_) {
            observed_.emplace(to, from);
            destinations_.emplace(from, to);
            observedIds_.push_back(next.id(from));
        }
        if (auto status = plan(next); !status) return status;
        if (auto status = discovery.finish(next, fingerprints_); !status) return status;
        return finalize(next);
    }

    const AssetRelinker* links() const { return links_ ? &*links_ : nullptr; }
    bool external() const { return external_ != 0; }
    FileMoves::Batch moves() const { return entries_; }
    std::span<const ProjectChange> changes() const { return edits_; }

    Status commit(ProjectTreeModel& model, ProjectChanges::Progress progress = nullptr, void* context = nullptr) {
        for (std::size_t i = 0; i < external_; ++i) {
            const auto& path = entries_[i].second;
            auto* expected = fingerprints_.find(observedIds_[i]);
            if (!expected || !expected->current(path))
                return fail("Asset changed again during synchronization: " + name(path));
        }
        auto result = FileMoves::apply(model, moves().subspan(external_), [&] {
            for (auto& edit : edits_) edit.path = destination(edit.path);
            return ProjectChanges::commit(root_, edits_, ProjectChangeDirection::Replace, {}, progress, context);
        });
        if (result) {
            for (const auto& [file, id] : refreshed_)
                if (auto updated = AssetFingerprint::read(file)) fingerprints_.put(id, *updated);
            fingerprints_.save(root_);
        }
        return result;
    }
    void accepted(AssetRegistry& next) const {
        if (!edits_.empty()) next.accepted(edits_.back());
    }
};
}
