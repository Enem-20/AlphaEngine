#pragma once
#include "ProjectChanges.hpp"
#include "SearchPaths.hpp"
#include <algorithm>
#include <SDL3/SDL_stdinc.h>
#include <vector>
#include <string>
#include <fstream>
#include <map>
#include <memory>
#include <stop_token>

namespace Editor {
struct ProjectSearch {
    using Path = std::filesystem::path;
    using Drafts = std::map<Path, std::string>;
    static constexpr std::size_t maxBytes = 2 * 1024 * 1024;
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
        bool capped{};
        unsigned skipped{};
    };
    struct Entry {
        Path path;
        std::string label;
        std::string cached;
        std::filesystem::file_time_type stamp{};
        bool binary{}, loaded{};
    };
    std::vector<Entry> files;
    static constexpr std::size_t cacheLimit = 512 * 1024;
    std::size_t cachedBytes{};
    Path indexedRoot;
    bool ready{};

    void index(const Path& root, std::stop_token stop, auto&& visit) {
        namespace fs = std::filesystem;
        ready = false;
        files.clear();
        cachedBytes = 0;
        indexedRoot = root;
        auto prefix = root.generic_u8string();
        if (!prefix.empty() && prefix.back() != u8'/') prefix += u8'/';
        const auto build = root / "build";
        std::error_code ec;
        for (fs::recursive_directory_iterator it(root, fs::directory_options::skip_permission_denied, ec),
             end;
             !ec && it != end && !stop.stop_requested(); it.increment(ec)) {
            const auto& path = it->path();
            std::error_code error;
            if (it->is_symlink(error) || error) continue;
            const auto name = path.filename();
            const bool metadata = name == ".git" || name == ".hg" || name == ".svn" ||
                                  name == ".codex" || name == ".codex-attachments" || name == ".agents";
            if (metadata || path == build) {
                if (it->is_directory(error)) it.disable_recursion_pending();
                continue;
            }
            if (it->is_directory(error)) {
                continue;
            }
            if (!it->is_regular_file(error)) continue;
            auto utf8 = path.generic_u8string();
            if (!utf8.starts_with(prefix)) continue;
            std::string label(utf8.begin() + prefix.size(), utf8.end());
            files.push_back({path, std::move(label)});
            visit(files.back(), true);
        }
        ready = !ec && !stop.stop_requested();
    }
    static bool readRaw(const Path& path, std::string& storage, Results& out, std::stop_token stop,
                        bool* binary = nullptr) {
        std::error_code error;
        const auto size = std::filesystem::file_size(path, error);
        if (error || size > maxBytes) {
            ++out.skipped;
            return false;
        }
        std::ifstream file(path, std::ios::binary);
        char chunk[8192];
        while (file && !stop.stop_requested()) {
            file.read(chunk, sizeof chunk);
            std::string_view block(chunk, file.gcount());
            if (block.contains('\0')) {
                if (binary) *binary = true;
                return false;
            }
            if (storage.size() + block.size() > size) return false;
            storage.append(block);
        }
        if (!file.eof() || storage.size() != size) return false;
        const bool text = ProjectChanges::text(storage);
        if (binary) *binary = !text;
        return text;
    }

    bool read(Entry& entry, std::string& storage, std::string_view& text, Results& out, std::stop_token stop) {
        std::error_code error;
        const auto stamp = std::filesystem::last_write_time(entry.path, error);
        if (error) return false;
        if (entry.stamp == stamp) {
            if (entry.binary) return false;
            if (entry.loaded) {
                text = entry.cached;
                return true;
            }
        }
        entry.stamp = stamp;
        entry.binary = entry.loaded = false;
        cachedBytes -= entry.cached.size();
        std::string{}.swap(entry.cached);
        if (!readRaw(entry.path, storage, out, stop, &entry.binary)) return false;
        std::erase(storage, '\r');
        if (storage.starts_with("\xef\xbb\xbf")) storage.erase(0, 3);
        if (storage.size() <= cacheLimit - cachedBytes) {
            cachedBytes += storage.size();
            entry.cached = std::move(storage);
            entry.loaded = true;
            text = entry.cached;
        } else text = storage;
        return true;
    }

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
        else if (!readRaw(entry.path, change.before, out, stop)) return;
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
    Results scan(const Path& root, std::string_view query, bool content, const Drafts& drafts,
                 std::stop_token stop = {}, std::optional<SearchOptions> options = {}, std::string_view include = {},
                 std::string_view exclude = {}, std::optional<std::string_view> replacement = {}) {
        Results out;
        if (query.empty() && content) return out;
        auto pattern = SearchPattern::compile(query, options.value_or(SearchOptions{.matchCase = content}));
        auto paths = SearchPaths::compile(include, exclude);
        if (!pattern || !paths) {
            out.error = !pattern ? pattern.error() : paths.error();
            return out;
        }
        std::size_t planBytes = 0;
        auto done = [&] { return out.capped || !out.error.empty() || stop.stop_requested(); };
        auto visit = [&](Entry& entry, bool fresh) {
            if (done() || !paths->includes(entry.label) ||
                (!fresh && !ProjectChanges::inside(root, entry.path))) return;
            if (replacement) {
                replace(entry, *pattern, *replacement, drafts, out, planBytes, stop);
                return;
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
                else if (!read(entry, storage, text, out, stop)) return;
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
        };
        if (!ready || indexedRoot != root || replacement) index(root, stop, visit);
        else
            for (auto& entry : files) {
                if (done()) break;
                visit(entry, false);
            }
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
