#pragma once

#include "SymbolSource.hpp"
#include "../project/ProjectFileIndex.hpp"
#include <memory>

namespace Editor {
class CrossIndex {
    using Path = std::filesystem::path;
    using Key = SymbolSource::Key;
    using Hit = SymbolSource::Hit;
    struct Entry {
        const Path* path;
        const Hit* hit;
    };
    std::map<Key, std::vector<Entry>> index_;
    std::map<const SymbolSource*, std::vector<const Key*>> resolved_;
    auto resolve(this auto& self, const Hit& hit) {
        if (hit.kind != "Local widget") return self.index_.find(hit.key());
        if (!hit.scope.empty()) {
            auto local = self.index_.find(Key{"Widget", hit.scope, hit.name});
            if (local != self.index_.end()) return local;
        }
        return self.index_.find(Key{"Screen", {}, hit.name});
    }

  public:
    using Source = std::shared_ptr<const SymbolSource>;
    using Files = std::map<Path, Source>;
    const Files files;
    const bool limited;
    explicit CrossIndex(Files sources, bool partial = false) : files(std::move(sources)), limited(partial) {
        for (const auto& [path, source] : files)
            for (const auto& hit : source->hits)
                if (hit.definition) index_.try_emplace(hit.key());
        for (const auto& [path, source] : files) {
            auto* keys = source->hits.size() > 8 ? &resolved_[source.get()] : nullptr;
            if (keys) keys->reserve(source->hits.size());
            for (const auto& hit : source->hits) {
                auto symbol = resolve(hit);
                if (keys) keys->push_back(symbol == index_.end() ? nullptr : &symbol->first);
                if (symbol != index_.end()) symbol->second.push_back({&path, &hit});
            }
        }
    }
    void each(const SymbolSource& source, std::size_t begin, std::size_t end, auto&& visit) const {
        if (end <= begin) return;
        const auto& hits = source.hits;
        const auto lookup = hits.size() > 8 ? resolved_.find(&source) : resolved_.end();
        for (auto it = std::ranges::upper_bound(hits, begin, {}, &Hit::end);
             it != hits.end() && it->begin < end; ++it) {
            if (lookup != resolved_.end()) {
                if (const auto* key = lookup->second[it - hits.begin()]) visit(*it, *key);
                continue;
            }
            auto target = resolve(*it);
            if (target != index_.end()) visit(*it, target->first);
        }
    }
    bool contains(std::string_view kind, std::string_view scope, std::string_view name) const {
        return index_.contains(Key{kind, scope, name});
    }
    const Hit* declaration(const LspEdit& edit) const {
        auto file = files.find(edit.path);
        if (file == files.end()) return nullptr;
        auto& hits = file->second->hits;
        auto it = std::ranges::lower_bound(hits, edit.range.start, {}, [](const Hit& hit) { return hit.range.start; });
        return it != hits.end() && it->definition && it->range.start == edit.range.start &&
               it->range.end == edit.range.end ? &*it : nullptr;
    }
    std::vector<LspLocation> locations(const Hit& hit, LspAction action) const {
        std::vector<LspLocation> results;
        if (action != LspAction::Definition && action != LspAction::References) return results;
        auto found = resolve(hit);
        if (found == index_.end()) return results;
        if (action == LspAction::References) results.reserve(found->second.size());
        for (auto& entry : found->second)
            if (action == LspAction::References || entry.hit->definition)
                results.push_back({*entry.path, entry.hit->range});
        return results;
    }
    void complete(std::string_view kind, std::string_view scope, auto&& offer) const {
        for (auto it = index_.lower_bound(Key{kind, scope, {}}); it != index_.end(); ++it) {
            const auto& [tag, owner, name] = it->first;
            if (tag != kind || owner != scope) break;
            offer(name);
        }
    }
    void local(const Path& file, auto&& offer) const {
        auto found = files.find(file);
        if (found == files.end()) return;
        for (const auto& hit : found->second->hits)
            if (hit.definition && hit.kind == "Widget") offer(hit.name);
    }
};

class CrossScanner {
    using Path = std::filesystem::path;
    using Files = CrossIndex::Files;
    struct Cached {
        ProjectFileIndex::Stamp stamp;
        std::uintmax_t size;
        CrossIndex::Source source;
    };
    ProjectFileIndex listing_;
    std::map<Path, Cached> disk_;
    std::shared_ptr<const CrossIndex> retired_;
    bool limited_{};
    static constexpr std::size_t budget = 24 * 1024 * 1024;

    static auto parse(std::string_view label, const std::string& text, unsigned revision) {
        auto source = std::make_shared<SymbolSource>();
        source->revision = revision;
        source->parse(label, text);
        return source;
    }
    void update(const Path& root, bool force, std::stop_token stop) {
        std::map<Path, Cached> files;
        std::size_t used{};
        limited_ = false;
        if (force) listing_ = {};
        listing_.projectSourcesOnly();
        if (listing_.update(root, stop)) {
            std::string text;
            listing_.each([&](const auto& entry) {
                if (stop.stop_requested()) return false;
                if (used >= budget) {
                    limited_ = true;
                    return false;
                }
                if (!SymbolSource::accepts(entry.label)) return true;
                std::error_code ec;
                auto stamp = fileStamp(entry.path, ec);
                if (ec) return true;
                auto bytes = std::filesystem::file_size(entry.path, ec);
                if (ec || bytes > ProjectFileIndex::maxBytes) return true;
                auto old = disk_.find(entry.path);
                if (!force && old != disk_.end() && old->second.stamp == stamp && old->second.size == bytes) {
                    if (old->second.source) used += old->second.source->bytes;
                    files.insert(disk_.extract(old));
                    return true;
                }
                text.clear();
                text.reserve(bytes);
                unsigned skipped{};
                if (!ProjectFileIndex::readRaw(entry.path, text, skipped, stop)) return true;
                std::erase(text, '\r');
                if (text.starts_with("\xef\xbb\xbf")) text.erase(0, 3);
                auto source = parse(entry.label, text, 0);
                used += source->bytes;
                if (source->hits.empty()) source.reset();
                files.emplace(entry.path, Cached{stamp, bytes, std::move(source)});
                return true;
            });
        }
        disk_ = std::move(files);
    }

  public:
    struct Draft {
        unsigned revision;
        std::shared_ptr<const std::string> text;
        bool limited{};
    };
    using Drafts = std::map<Path, Draft>;
    std::shared_ptr<const CrossIndex> build(const Path& root, const Drafts& drafts,
                                            std::shared_ptr<const CrossIndex> previous,
                                            bool scan, bool force, std::stop_token stop) {
        retired_.reset();
        if (scan) update(root, force, stop);
        Files files;
        bool partial = limited_;
        for (const auto& [path, entry] : disk_)
            if (entry.source) files.emplace(path, entry.source);
        std::size_t used{};
        for (const auto& [path, draft] : drafts) {
            if (stop.stop_requested()) return {};
            if (!draft.text || used >= budget) {
                partial |= draft.limited || used >= budget;
                files.erase(path);
                continue;
            }
            if (previous && !force) {
                auto old = previous->files.find(path);
                if (old != previous->files.end() && old->second->draft.lock() == draft.text) {
                    used += old->second->bytes;
                    files[path] = old->second;
                    continue;
                }
            }
            auto bytes = path.lexically_relative(root).generic_u8string();
            std::string label(bytes.begin(), bytes.end());
            if (SymbolSource::accepts(label)) {
                auto source = parse(label, *draft.text, draft.revision);
                source->draft = draft.text;
                used += source->bytes;
                files[path] = std::move(source);
            }
        }
        if (stop.stop_requested()) return {};
        for (const auto& [path, source] : files) partial |= source->limited;
        if (previous && previous->limited == partial && previous->files == files) return previous;
        retired_ = std::move(previous);
        return std::make_shared<CrossIndex>(std::move(files), partial);
    }
};
}
