#pragma once

#include <Alpha/Engine/SaveFile.hpp>
#include "../core/FileStamp.hpp"
#include "../core/Utf8.hpp"
#include <algorithm>
#include <chrono>
#include <filesystem>
#include <Alpha/Contracts/IO.hpp>
#include <optional>
#include <stop_token>
#include <vector>

namespace Editor {
class ProjectFileIndex {
  public:
    using Path = std::filesystem::path;
    using Stamp = std::filesystem::file_time_type;
    static constexpr std::size_t maxBytes = 2 * 1024 * 1024;
    static constexpr std::size_t cacheLimit = 512 * 1024;
    struct Entry {
        Path path;
        std::string label, cached;
        Stamp stamp{};
        bool binary{}, loaded{}, recheck{};
    };

  private:
    struct Directory {
        Path path;
        std::string prefix;
        std::optional<Stamp> stamp;
        std::vector<Entry> files;
        std::vector<Directory> children;
        bool recheck{};
    };
    Directory root_;
    std::size_t count_{}, cachedBytes_{}, revision_{};

    static bool coarseAndRecent(Stamp stamp) {
        using namespace std::chrono;
        return floor<seconds>(stamp) == stamp && stamp > Stamp::clock::now() - seconds(2);
    }
    static bool isText(std::string_view input) {
        char32_t codepoint{};
        while (!input.empty()) {
            if (!Utf8::next(input, codepoint)) return false;
            if (codepoint < 32 && codepoint != '\n' && codepoint != '\r' &&
                codepoint != '\t' && codepoint != '\f') return false;
        }
        return true;
    }
    bool projectSources_{};
    bool excluded(const Path& path, bool root) const {
        if (projectSources_ && root && (path == "backups" || path == "external" || path == "licenses" ||
                                       path.filename().generic_string().starts_with('.'))) return true;
        return path == ".git" || path == ".hg" || path == ".svn" || path == ".codex" ||
               path == ".codex-attachments" || path == ".agents" ||
               (root && (path == "build" || path == "asset-guids.json"));
    }
    void discard(const Entry& file) {
        --count_;
        cachedBytes_ -= file.cached.size();
    }
    void discard(const Directory& directory) {
        for (const auto& file : directory.files) discard(file);
        for (const auto& child : directory.children) discard(child);
    }
    Alpha::Engine::Status refresh(Directory& directory, std::stop_token stop) {
        namespace fs = std::filesystem;
        std::error_code error;
        if (!fs::is_directory(fs::symlink_status(directory.path, error)) || error)
            return Alpha::Engine::fail("Search directory changed: " + directory.path.filename().string());
        const auto stamp = fileStamp(directory.path, error);
        if (error) return Alpha::Engine::fail("Cannot check search directory: " + error.message());
        if (directory.stamp != stamp || directory.recheck) {
            std::vector<std::pair<Path, bool>> entries;
            for (fs::directory_iterator it(directory.path, fs::directory_options::skip_permission_denied, error),
                 end; !error && it != end && !stop.stop_requested(); it.increment(error)) {
                auto name = it->path().filename();
                if (excluded(name, directory.prefix.empty())) continue;
                std::error_code statusError;
                if (it->is_symlink(statusError) || statusError) continue;
                const bool folder = it->is_directory(statusError);
                if (!statusError && (folder || it->is_regular_file(statusError)))
                    entries.emplace_back(it->path(), folder);
            }
            if (stop.stop_requested()) return {};
            if (error) return Alpha::Engine::fail("Cannot list search directory: " + error.message());
            std::ranges::sort(entries, {}, &std::pair<Path, bool>::first);
            bool changed = directory.stamp != stamp ||
                           entries.size() != directory.files.size() + directory.children.size();
            std::vector<Entry> files;
            std::vector<Directory> children;
        bool recheck{};
            const auto folders = std::ranges::count(entries, true, &std::pair<Path, bool>::second);
            children.reserve(folders);
            files.reserve(entries.size() - folders);
            auto oldFile = directory.files.begin();
            auto oldFolder = directory.children.begin();
            for (auto& [path, folder] : entries) {
                if (folder) {
                    while (oldFolder != directory.children.end() && oldFolder->path < path) discard(*oldFolder++);
                    if (oldFolder != directory.children.end() && oldFolder->path == path) {
                        children.push_back(std::move(*oldFolder++));
                        continue;
                    }
                } else {
                    while (oldFile != directory.files.end() && oldFile->path < path) discard(*oldFile++);
                    if (oldFile != directory.files.end() && oldFile->path == path) {
                        if (directory.stamp != stamp) {
                            cachedBytes_ -= oldFile->cached.size();
                            std::string{}.swap(oldFile->cached);
                            oldFile->loaded = oldFile->binary = false;
                        }
                        files.push_back(std::move(*oldFile++));
                        continue;
                    }
                    ++count_;
                }
                changed = true;
                auto utf8 = path.filename().generic_u8string();
                auto label = directory.prefix + std::string(utf8.begin(), utf8.end());
                if (folder) {
                    label += '/';
                    children.emplace_back(std::move(path), std::move(label));
                } else {
                    files.emplace_back(std::move(path), std::move(label));
                }
            }
            while (oldFile != directory.files.end()) discard(*oldFile++);
            while (oldFolder != directory.children.end()) discard(*oldFolder++);
            directory.files = std::move(files);
            directory.children = std::move(children);
            directory.stamp = stamp;
            directory.recheck = coarseAndRecent(stamp);
            if (changed) ++revision_;
        }
        for (auto& child : directory.children) {
            if (stop.stop_requested()) break;
            if (auto status = refresh(child, stop); !status) return status;
        }
        return {};
    }
    static bool visit(Directory& directory, auto& fn) {
        for (auto& file : directory.files)
            if (!fn(file)) return false;
        for (auto& child : directory.children)
            if (!visit(child, fn)) return false;
        return true;
    }

  public:
    std::size_t size() const { return count_; }
    std::size_t revision() const { return revision_; }
    std::size_t cachedBytes() const { return cachedBytes_; }

    void projectSourcesOnly() { projectSources_ = true; }
    Alpha::Engine::Status update(const Path& root, std::stop_token stop) {
        if (root_.path != root) {
            root_ = {root, {}};
            count_ = cachedBytes_ = 0;
            ++revision_;
        }
        return refresh(root_, stop);
    }
    void each(auto&& fn) { static_cast<void>(visit(root_, fn)); }

    static bool readRaw(const Path& path, std::string& storage, unsigned& skipped, std::stop_token stop,
                        bool* binary = nullptr) {
        namespace fs = std::filesystem;
        std::error_code error;
        if (!fs::is_regular_file(fs::symlink_status(path, error)) || error) {
            ++skipped;
            return false;
        }
        const auto size = fs::file_size(path, error);
        if (error || size > maxBytes) {
            ++skipped;
            return false;
        }
        Alpha::IO::InputFile file(path, Alpha::IO::binary);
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
        const bool text = isText(storage);
        if (binary) *binary = !text;
        return text;
    }
    bool read(Entry& entry, std::string& storage, std::string_view& text, unsigned& skipped, std::stop_token stop) {
        std::error_code error;
        const auto stamp = fileStamp(entry.path, error);
        if (error) return false;
        if (entry.stamp == stamp && !entry.recheck) {
            if (entry.binary) return false;
            if (entry.loaded) {
                text = entry.cached;
                return true;
            }
        }
        entry.stamp = stamp;
        entry.recheck = coarseAndRecent(stamp);
        entry.binary = entry.loaded = false;
        cachedBytes_ -= entry.cached.size();
        std::string{}.swap(entry.cached);
        if (!readRaw(entry.path, storage, skipped, stop, &entry.binary)) return false;
        std::erase(storage, '\r');
        if (storage.starts_with("\xef\xbb\xbf")) storage.erase(0, 3);
        if (storage.size() <= cacheLimit - cachedBytes_) {
            cachedBytes_ += storage.size();
            entry.cached = std::move(storage);
            entry.loaded = true;
            text = entry.cached;
        } else text = storage;
        return true;
    }
};
}
