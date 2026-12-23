#pragma once
#include "ProjectChanges.hpp"
#include "ProjectFileIndex.hpp"
#include "SearchPaths.hpp"
#include <algorithm>
#include <vector>
#include <string>
#include <map>
#include <stop_token>

namespace Editor {
struct ProjectSearch {
    using Path = std::filesystem::path;
    using Drafts = std::map<Path, std::string>;
    static constexpr std::size_t maxBytes = ProjectFileIndex::maxBytes;
    static constexpr std::size_t cacheLimit = ProjectFileIndex::cacheLimit;
    static constexpr std::size_t maxHits = 2000;
    struct Hit {
        Path path;
        std::string label, preview;
        std::size_t offset{}, length{};
    };
    struct Results {
        std::vector<Hit> hits;
        std::vector<ProjectChange> changes;
        std::string error;
        std::size_t replacements{};
        bool capped{}, unchanged{};
        unsigned skipped{};
    };
  private:
    ProjectFileIndex files_;
    std::size_t scannedRevision_{};
    using Entry = ProjectFileIndex::Entry;

    static std::string preview(std::string_view text, std::size_t start, std::size_t at, std::size_t end) {
        start = std::max(start, at > 30 ? at - 30 : 0);
        while (start < at && (text[start] & 0xc0) == 0x80) ++start;
        auto last = std::min({text.size(), end, at + 96});
        while (last < text.size() && (text[last] & 0xc0) == 0x80) --last;
        std::string sample(text.substr(start, last - start));
        std::ranges::replace(sample, '\t', ' ');
        return sample;
    }
    static std::string excerpt(std::string_view text) {
        auto end = std::min<std::size_t>(48, text.size());
        while (end < text.size() && (text[end] & 0xc0) == 0x80) --end;
        std::string fragment(text.substr(0, end));
        std::ranges::replace(fragment, '\n', ' ');
        std::ranges::replace(fragment, '\t', ' ');
        if (end < text.size()) fragment += "...";
        return fragment.empty() ? "(empty)" : fragment;
    }

    void replace(Entry& entry, const SearchPattern& pattern, std::string_view replacement, const Drafts& drafts,
                 Results& out, std::size_t& planBytes, std::stop_token stop) {
        ProjectChange change;
        change.path = entry.path;
        auto draft = drafts.find(entry.path);
        change.draft = draft != drafts.end();
        if (change.draft) change.before = draft->second;
        else if (!files_.readRaw(entry.path, change.before, out.skipped, stop)) return;
        auto normalized = ProjectChanges::normalized(change.before);
        ProjectChanges::FileText bytes(change.before);
        std::size_t copied{};
        auto result = pattern.scan(normalized, [&](SearchSpan span, std::string_view value) {
            if (normalized.substr(span.begin, span.end - span.begin) == value) return true;
            if (change.count == 0) {
                change.first = span;
                change.preview = excerpt(normalized.substr(span.begin, span.end - span.begin)) + "  →  " + excerpt(value);
            }
            ++change.count;
            const auto start = bytes.seek(span.begin);
            change.after.append(change.before, copied, start - copied);
            bytes.append(change.after, value);
            copied = bytes.seek(span.end);
            return change.after.size() <= SearchPattern::maxReplacementBytes;
        }, stop, replacement);
        if (!result) {
            out.error = entry.label + ": " + result.error();
            return;
        }
        if (stop.stop_requested() || !change.count) return;
        change.after.append(change.before, copied);
        constexpr std::size_t maxPlanBytes = 64 * 1024 * 1024;
        if (change.after.size() > SearchPattern::maxReplacementBytes ||
            change.after.size() + change.before.size() > maxPlanBytes - planBytes) {
            out.error = "Replacement is too large. Narrow the search using file filters.";
            return;
        }
        planBytes += change.before.size() + change.after.size();
        const auto line = 1 + std::ranges::count(std::string_view(normalized).substr(0, change.first.begin), '\n');
        out.hits.push_back({entry.path, entry.label + ":" + std::to_string(line) + "  (" +
                                       std::to_string(change.count) + ")", change.preview, change.first.begin,
                            change.first.end - change.first.begin});
        out.replacements += change.count;
        out.changes.push_back(std::move(change));
    }
  public:
    std::size_t indexedFiles() const { return files_.size(); }
    std::size_t cachedBytes() const { return files_.cachedBytes(); }

    Results scan(const Path& root, std::string_view query, bool content, const Drafts& drafts,
                 std::stop_token stop = {}, std::optional<SearchOptions> options = {}, std::string_view include = {},
                 std::string_view exclude = {}, std::optional<std::string_view> replacement = {}, bool onlyIfChanged = false) {
        Results out;
        if (query.empty() && content) return out;
        if (auto status = files_.update(root, stop); !status) {
            out.error = status.error();
            return out;
        }
        if (onlyIfChanged && scannedRevision_ == files_.revision()) {
            out.unchanged = true;
            return out;
        }
        auto pattern = SearchPattern::compile(query, options.value_or(SearchOptions{.matchCase = content}));
        auto paths = SearchPaths::compile(include, exclude);
        if (!pattern || !paths) {
            out.error = !pattern ? pattern.error() : paths.error();
            return out;
        }
        std::size_t planBytes = 0;
        auto done = [&] { return out.capped || !out.error.empty() || stop.stop_requested(); };
        auto visit = [&](Entry& entry) {
            if (done()) return false;
            if (!paths->includes(entry.label)) return true;
            if (replacement) {
                replace(entry, *pattern, *replacement, drafts, out, planBytes, stop);
                return !done();
            }
            if (!content) {
                if (query.empty()) out.hits.push_back({entry.path, entry.label, {}});
                else if (auto result = pattern->scan(entry.label, [&](SearchSpan, auto) {
                    out.hits.push_back({entry.path, entry.label, {}});
                    return false;
                }, stop); !result) out.error = result.error();
            } else {
                std::string storage;
                std::string_view text;
                if (auto draft = drafts.find(entry.path); draft != drafts.end()) text = draft->second;
                else if (!files_.read(entry, storage, text, out.skipped, stop)) return !done();
                std::size_t line = 1, begin = 0;
                auto lineEnd = text.find('\n');
                auto result = pattern->scan(text, [&](SearchSpan span, auto) {
                    while (lineEnd < span.begin) {
                        ++line;
                        begin = lineEnd + 1;
                        lineEnd = text.find('\n', begin);
                    }
                    out.hits.push_back({entry.path, entry.label + ":" + std::to_string(line),
                                        preview(text, begin, span.begin, lineEnd), span.begin, span.end - span.begin});
                    return out.hits.size() < maxHits;
                }, stop);
                if (!result) out.error = entry.label + ": " + result.error();
            }
            out.capped = out.hits.size() >= maxHits;
            return !done();
        };
        files_.each(visit);
        if (!stop.stop_requested()) scannedRevision_ = files_.revision();
        std::ranges::stable_sort(out.hits, {}, &Hit::path);
        std::ranges::sort(out.changes, {}, &ProjectChange::path);
        if (replacement && !out.error.empty()) {
            out.changes.clear();
            out.replacements = 0;
        }
        return out;
    }
};

}
