#pragma once

#include <Alpha/Contracts/IO.hpp>
#include "DebugTypes.hpp"
#include <Alpha/Contracts/LuaDebug.hpp>
#include <algorithm>
#include <array>
#include <charconv>
#include <condition_variable>
#include <future>
#include <map>
#include <mutex>
#include <set>
#include <span>
#include <thread>
#include <utility>
#include <vector>

namespace Editor {
class LuaSources {
    using Id = Alpha::LuaDebug::Id;
    using Path = Alpha::LuaDebug::Path;
    struct File {
        std::size_t offset, size;
        std::array<Id, 4> keys;
    };
    struct Alias {
        Id id;
        std::size_t file;
    };
    Path root_;
    std::u8string names_;
    std::vector<File> files_;
    std::vector<Alias> aliases_;
    std::string points_;
    std::size_t known_{};

    std::u8string_view name(const File& file) const {
        return {names_.data() + file.offset, file.size};
    }
    std::size_t find(std::u8string_view path, std::size_t count) const {
        const auto first = files_.begin(), last = first + count;
        auto it = std::lower_bound(first, last, path, [&](const File& file, auto key) { return name(file) < key; });
        return it == last || name(*it) != path ? count : std::size_t(it - first);
    }
    void add(std::u8string_view path, Id content = {}) {
        using namespace Alpha::LuaDebug;
        const std::string_view text{reinterpret_cast<const char*>(path.data()), path.size()};
        Id shortName{};
        for (std::string_view base : {"src/scripts/lua/", "assets/"})
            if (text.starts_with(base)) shortName = pathKey(text.substr(base.size()));
        files_.push_back({names_.size(), path.size(), {portableKey(text), pathKey(text), shortName, content}});
        names_.append(path);
    }
    std::size_t lookup(Id id) const {
        auto it = std::ranges::lower_bound(aliases_, id, {}, &Alias::id);
        return it == aliases_.end() || it->id != id ? files_.size() : it->file;
    }
    void record(Id id, int line) {
        char buffer[40];
        auto* p = std::to_chars(buffer, buffer + 20, id).ptr;
        *p++ = ' ';
        p = std::to_chars(p, p + 11, line).ptr;
        *p++ = '\n';
        points_.append(buffer, p);
    }
    void rebuild() {
        std::ranges::sort(files_, {}, [&](const File& file) { return name(file); });
        aliases_.clear();
        aliases_.reserve(files_.size() * 4);
        for (std::size_t file = 0; file < files_.size(); ++file)
            for (Id id : files_[file].keys)
                if (id) aliases_.push_back({id, file});
        std::ranges::sort(aliases_, {}, &Alias::id);
        points_.clear();
        points_.reserve(aliases_.size() * 23);
        std::size_t count{};
        for (const auto& item : aliases_) {
            if (count && aliases_[count - 1].id == item.id) {
                auto& file = aliases_[count - 1].file;
                if (file != item.file) file = files_.size();
            } else aliases_[count++] = item;
        }
        aliases_.resize(count);
        for (auto [id, file] : aliases_)
            if (file < files_.size()) record(id, 0);
        known_ = points_.size();
    }
    void index(const Path& file, std::stop_token stop) {
        if (file.extension() != ".lua") return;
        std::error_code ec;
        if (!std::filesystem::is_regular_file(std::filesystem::symlink_status(file, ec))) return;
        const auto path = file.lexically_relative(root_).generic_u8string();
        Alpha::IO::InputFile input(file, Alpha::IO::binary);
        if (!input) return add(path);
        char block[32768];
        input.read(block, sizeof(block));
        auto id = Alpha::LuaDebug::key({block, std::size_t(input.gcount())});
        while (!stop.stop_requested() && input.read(block, sizeof(block)).gcount() > 0)
            id = Alpha::LuaDebug::extend(id, {block, std::size_t(input.gcount())});
        add(path, input.eof() ? id : 0);
    }

  public:
    static LuaSources scan(const Path& root, std::span<const DebugBreakpoint> points, std::stop_token stop) {
        namespace fs = std::filesystem;
        if (stop.stop_requested()) return {};
        LuaSources sources;
        sources.root_ = root;
        for (const auto& dir : {root / "src", root / "assets"}) {
            std::error_code ec;
            if (!fs::is_directory(fs::symlink_status(dir, ec))) continue;
            for (fs::recursive_directory_iterator it(dir, fs::directory_options::skip_permission_denied, ec), end;
                 !ec && it != end; it.increment(ec)) {
                if (stop.stop_requested()) return {};
                sources.index(it->path(), stop);
            }
        }
        if (stop.stop_requested()) return {};
        sources.rebuild();
        sources.update(points, stop);
        return sources;
    }
    void update(std::span<const DebugBreakpoint> points, std::stop_token stop = {}) {
        std::map<std::u8string, std::set<int>> byFile;
        for (const auto& point : points) {
            if (point.line < 1 || point.file.extension() != ".lua") continue;
            const auto relative = (root_ / point.file).lexically_normal().lexically_relative(root_);
            if (relative.empty() || *relative.begin() == "..") continue;
            byFile[relative.generic_u8string()].insert(point.line);
        }
        const auto count = files_.size();
        for (const auto& [path, lines] : byFile)
            if (find(path, count) == count) add(path);
        if (count != files_.size()) rebuild();
        points_.resize(known_);
        for (const auto& [path, lines] : byFile) {
            if (stop.stop_requested()) return;
            const auto file = find(path, files_.size());
            for (Id id : files_[file].keys)
                if (id && lookup(id) == file)
                    for (int line : lines) record(id, line);
        }
    }
    const std::string& points() const { return points_; }
    Path resolve(Id id) const {
        const auto file = lookup(id);
        return file == files_.size() ? Path{} : root_ / name(files_[file]);
    }
};

class LuaSourceIndex {
    using Task = std::packaged_task<LuaSources()>;
    std::mutex mutex_;
    std::condition_variable_any changed_;
    std::stop_source cancel_;
    Task pending_;
    std::future<LuaSources> result_;
    std::jthread worker_;

    void run(std::stop_token stop) {
        std::unique_lock lock(mutex_);
        while (changed_.wait(lock, stop, [&] { return pending_.valid(); })) {
            auto task = std::move(pending_);
            lock.unlock();
            task();
            task = {};
            lock.lock();
        }
    }

  public:
    ~LuaSourceIndex() { cancel(); }
    void begin(const std::filesystem::path& root, std::span<const DebugBreakpoint> points) {
        cancel();
        cancel_ = std::stop_source{};
        Task task([root, copy = std::vector(points.begin(), points.end()), stop = cancel_.get_token()] {
            return LuaSources::scan(root, copy, stop);
        });
        result_ = task.get_future();
        std::lock_guard lock(mutex_);
        pending_ = std::move(task);
        if (!worker_.joinable()) worker_ = std::jthread([this](auto stop) { run(stop); });
        changed_.notify_one();
    }
    void cancel() {
        cancel_.request_stop();
        result_ = {};
    }
    bool ready() const {
        return result_.valid() && result_.wait_for(std::chrono::seconds(0)) == std::future_status::ready;
    }
    void wait() const { result_.wait(); }
    LuaSources take() { return result_.get(); }
};
}
