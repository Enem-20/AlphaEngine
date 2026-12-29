#pragma once

#include "../core/Utf8.hpp"
#include <Alpha/Engine/SaveFile.hpp>
#include <Alpha/Engine/System.hpp>
#include <Alpha/Json/Json.hpp>
#include <algorithm>
#include <chrono>
#include <thread>
#include <vector>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windef.h>
#include <winbase.h>
#include <winerror.h>
#include <stringapiset.h>
#else
#include <cerrno>
#include <fcntl.h>
#include <sys/file.h>
#include <unistd.h>
#endif

namespace Editor {
class RecentProjects {
    using Path = std::filesystem::path;
    using Paths = std::vector<Path>;
    using Status = Alpha::Engine::Status;
    static constexpr std::size_t limit = 12;
    Path file_;
    Paths paths_;

    // The SDK atomically replaces the document. Lock a stable sibling so two
    // editors cannot lose each other's updates. A crash releases the OS lock.
    class WriteLock {
#ifdef _WIN32
        HANDLE handle_ = INVALID_HANDLE_VALUE;
#else
        int handle_ = -1;
#endif
      public:
        WriteLock() = default;
        WriteLock(const WriteLock&) = delete;
        WriteLock& operator=(const WriteLock&) = delete;
        ~WriteLock() {
#ifdef _WIN32
            if (handle_ != INVALID_HANDLE_VALUE) CloseHandle(handle_);
#else
            if (handle_ >= 0) ::close(handle_);
#endif
        }
        bool acquire(Path name) {
            name += ".lock";
#ifndef _WIN32
            handle_ = ::open(name.c_str(), O_CREAT | O_RDWR | O_CLOEXEC | O_NOFOLLOW, 0600);
            if (handle_ < 0) return false;
#endif
            const auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds(200);
            do {
#ifdef _WIN32
                handle_ = CreateFileW(name.c_str(), GENERIC_WRITE, 0, nullptr, OPEN_ALWAYS,
                                      FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
                if (handle_ != INVALID_HANDLE_VALUE) return true;
                if (GetLastError() != ERROR_SHARING_VIOLATION) return false;
#else
                if (::flock(handle_, LOCK_EX | LOCK_NB) == 0) return true;
                if (errno != EWOULDBLOCK && errno != EINTR) return false;
#endif
                std::this_thread::sleep_for(std::chrono::milliseconds(2));
            } while (std::chrono::steady_clock::now() < end);
            return false;
        }
    };

    static Path normalize(Path path) {
        path = path.lexically_normal();
        if (!path.has_filename() && path != path.root_path()) path = path.parent_path();
        return path;
    }
    static bool same(const Path& a, const Path& b) {
#ifdef _WIN32
        return CompareStringOrdinal(a.c_str(), -1, b.c_str(), -1, TRUE) == CSTR_EQUAL;
#else
        return a == b;
#endif
    }
    static bool valid(std::string_view text) {
        if (text.empty() || text.contains('\0')) return false;
        char32_t point{};
        while (!text.empty())
            if (!Utf8::next(text, point)) return false;
        return true;
    }
    static std::string utf8(const Path& path) {
        auto text = path.u8string();
        return {text.begin(), text.end()};
    }

    // Do not probe project paths on startup. A disconnected drive must not
    // delay the launcher or remove an entry from the user's history.
    Status read(Paths& out) const {
        namespace fs = std::filesystem;
        using Alpha::Engine::fail;
        if (file_.empty()) return fail("Cannot locate the user configuration directory");
        std::error_code ec;
        auto state = fs::symlink_status(file_, ec);
        if (state.type() == fs::file_type::not_found) return {};
        if (ec || !fs::is_regular_file(state) || fs::file_size(file_, ec) > 1024 * 1024 || ec)
            return fail("Invalid recent projects file");
        auto bytes = Alpha::Engine::readDocumentFile(file_);
        if (!bytes) return fail(bytes.error());
        auto json = Alpha::Json::Codec{}.parse(*bytes);
        auto* list = json ? json->getIf<Alpha::Json::Array>() : nullptr;
        if (!list) return {};
        for (const auto& entry : *list) {
            auto* text = entry.getIf<std::string>();
            if (!text || !valid(*text)) continue;
            auto path = normalize(Path(std::u8string(text->begin(), text->end())));
            if (path.is_absolute() && std::ranges::none_of(out, [&](const Path& p) { return same(p, path); }))
                out.push_back(std::move(path));
            if (out.size() == limit) break;
        }
        return {};
    }

    Status update(Path root, bool keep) {
        namespace fs = std::filesystem;
        using Alpha::Engine::fail;
        if (file_.empty()) return fail("Cannot locate the user configuration directory");
        if (root.empty() || !valid(utf8(root))) return fail("Invalid project path");
        std::error_code ec;
        root = normalize(fs::absolute(root, ec));
        if (ec) return fail("Cannot resolve project path");
        if (file_.has_parent_path()) fs::create_directories(file_.parent_path(), ec);
        if (ec) return fail("Cannot create the editor configuration directory");
        WriteLock lock;
        if (!lock.acquire(file_)) return fail("Cannot lock recent projects for writing");
        Paths next;
        if (auto status = read(next); !status) return status;
        std::erase_if(next, [&](const Path& path) { return same(path, root); });
        if (keep) next.insert(next.begin(), std::move(root));
        if (next.size() > limit) next.resize(limit);
        Alpha::Json::Array entries;
        for (const auto& path : next)
            entries.emplace_back(utf8(path));
        auto bytes = Alpha::Json::Codec{}.serialize(std::move(entries));
        if (!bytes) return fail(bytes.error());
        if (auto status = Alpha::Engine::writeDocumentFile(file_, *bytes); !status) return status;
        paths_ = std::move(next);
        return {};
    }

  public:
    RecentProjects() {
        if (auto root = Alpha::Engine::userConfigDirectory())
            file_ = *root / "AlphaEngine" / "AlphaEditor" / "recent-projects.json";
    }
    explicit RecentProjects(Path file) : file_(std::move(file)) {}
    Status load() {
        Paths next;
        if (auto status = read(next); !status) return status;
        paths_ = std::move(next);
        return {};
    }
    const Paths& paths() const { return paths_; }
    Status remember(const Path& root) { return update(root, true); }
    Status forget(const Path& root) { return update(root, false); }
};
} // namespace Editor
