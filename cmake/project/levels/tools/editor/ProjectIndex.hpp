#pragma once
#include <filesystem>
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
        std::size_t offset{};
    };
    struct Results {
        std::vector<Hit> hits;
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
            if (it->is_directory(error)) {
                if (path.filename() == ".git" || path == build) it.disable_recursion_pending();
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
    bool read(Entry& entry, std::string& storage, std::string_view& text, Results& out, std::stop_token stop,
              bool fresh) {
        namespace fs = std::filesystem;
        auto& path = entry.path;
        std::error_code error;
        auto stamp = fs::last_write_time(path, error);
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
        if (!fresh && (fs::canonical(path, error) != path || error || !fs::is_regular_file(path, error)))
            return false;
        auto size = fs::file_size(path, error);
        if (size > maxBytes || error) {
            ++out.skipped;
            return false;
        }
        std::ifstream file(path, std::ios::binary);
        char chunk[8192];
        while (file && !stop.stop_requested()) {
            file.read(chunk, sizeof chunk);
            std::string_view block(chunk, file.gcount());
            if (block.contains('\0')) {
                entry.binary = true;
                break;
            }
            if (storage.size() + block.size() > size) break;
            storage.append(block);
        }
        if (entry.binary || !file.eof() || storage.size() != size) return false;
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
    Results scan(const Path& root, std::string_view query, bool content, const Drafts& drafts,
                 std::stop_token stop = {}) {
        namespace fs = std::filesystem;
        Results out;
        if (query.empty() && content) return out;
        const std::string filter(query);
        auto visit = [&](Entry& entry, bool fresh) {
            auto& path = entry.path;
            auto& label = entry.label;
            if (out.capped || stop.stop_requested()) return;
            if (!content) {
                if (query.empty() || SDL_strcasestr(label.c_str(), filter.c_str()))
                    out.hits.push_back({path, label, {}});
            } else {
                std::string storage;
                std::string_view text;
                if (auto draft = drafts.find(path); draft != drafts.end()) text = draft->second;
                else if (!read(entry, storage, text, out, stop, fresh)) return;
                std::size_t line = 1, begin = 0;
                auto lineEnd = text.find('\n');
                for (auto at = text.find(query); at != text.npos; at = text.find(query, at + query.size())) {
                    while (lineEnd < at) {
                        ++line;
                        begin = lineEnd + 1;
                        lineEnd = text.find('\n', begin);
                    }
                    auto start = std::max(begin, at > 30 ? at - 30 : 0);
                    while (start < at && (text[start] & 0xc0) == 0x80) ++start;
                    auto last = std::min({text.size(), lineEnd, at + 96});
                    while (last < text.size() && (text[last] & 0xc0) == 0x80) --last;
                    std::string preview(text.substr(start, last - start));
                    std::replace(preview.begin(), preview.end(), '\t', ' ');
                    out.hits.push_back({path, label + ":" + std::to_string(line), std::move(preview), at});
                    if (out.hits.size() >= maxHits || stop.stop_requested()) break;
                }
            }
            out.capped = out.hits.size() >= maxHits;
        };
        if (!ready || indexedRoot != root) index(root, stop, visit);
        else
            for (auto& entry : files) {
                if (out.capped || stop.stop_requested()) break;
                visit(entry, false);
            }
        std::ranges::stable_sort(out.hits, {}, &Hit::path);
        return out;
    }
};

}
