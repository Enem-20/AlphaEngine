#pragma once
#include <optional>

#include "../core/Utf8.hpp"
#include "AssetFingerprint.hpp"
#include <Alpha/Engine/SaveFile.hpp>
#include <algorithm>
#include <Alpha/Contracts/IO.hpp>
#include <map>
#include <vector>

#ifdef _WIN32
#include <windef.h>
#include <winbase.h>
#else
#include <fcntl.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace Editor::Vcs {
using Alpha::Engine::Result;
using Alpha::Engine::Status;

// The active workspace owns this index. Reads of the index never touch the
// filesystem. The document and its original are immutable plain files, with
// one atomically published reference per relative path.
class LocalDrafts {
    using Path = std::filesystem::path;
    struct Entry { std::string base, draft; };
    std::map<Path, Entry> entries_;
    Path root_, folder_;
    std::string scope_;
    static constexpr std::size_t maxPath = 128 * 1024;
    static constexpr std::size_t digestSize = 16, header = 3 * digestSize;

    // Editors in other processes use the same sibling lock. It survives an
    // atomic replacement of a reference and the OS releases it on exit.
    class Lock {
#ifdef _WIN32
        HANDLE file_ = INVALID_HANDLE_VALUE;
#else
        int file_ = -1;
#endif
      public:
        Lock() = default;
        Lock(const Lock&) = delete;
        Lock& operator=(const Lock&) = delete;
        ~Lock() {
#ifdef _WIN32
            if (file_ != INVALID_HANDLE_VALUE) CloseHandle(file_);
#else
            if (file_ >= 0) ::close(file_);
#endif
        }
        bool acquire(const Path& file) {
#ifdef _WIN32
            file_ = CreateFileW(file.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_ALWAYS,
                                FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
            BY_HANDLE_FILE_INFORMATION info{};
            return file_ != INVALID_HANDLE_VALUE && GetFileInformationByHandle(file_, &info) &&
                   info.nNumberOfLinks == 1 && !(info.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT);
#else
            file_ = ::open(file.c_str(), O_CREAT | O_RDWR | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK, 0600);
            struct stat info{};
            return file_ >= 0 && ::fstat(file_, &info) == 0 && S_ISREG(info.st_mode) && info.st_nlink == 1 &&
                   ::flock(file_, LOCK_EX | LOCK_NB) == 0;
#endif
        }
    };

    static std::string utf8(const Path& path) {
        auto text = path.generic_u8string();
        return {text.begin(), text.end()};
    }
    static bool validText(std::string_view text) {
        if (text.empty() || text.size() > maxPath || text.contains('\\') || text.contains(':')) return false;
        char32_t point{};
        while (!text.empty()) if (!Utf8::next(text, point) || point < 32) return false;
        return true;
    }
    static bool valid(const Path& path) {
        if (path.has_root_path() || !path.has_filename() || !validText(utf8(path))) return false;
        for (const auto& part : path) {
            auto name = utf8(part);
            for (char& c : name) if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
            if (name == "." || name == ".." || name == ".git") return false;
#ifdef _WIN32
            if (name.ends_with('.') || name.ends_with(' ')) return false;
#endif
        }
        return true;
    }
    static bool directory(const Path& path, bool create = false, const Path& exclude = {}) {
        namespace fs = std::filesystem;
        if (!path.is_absolute() || path.native().contains(Path::value_type{})) return false;
        std::error_code ec;
        auto current = path.root_path();
        for (const auto& part : path.relative_path()) {
            if (part == "." || part == "..") return false;
            current /= part;
            auto state = fs::symlink_status(current, ec);
            if (create && state.type() == fs::file_type::not_found) {
                fs::create_directory(current, ec);
                if (ec) return false;
                state = fs::symlink_status(current, ec);
            }
            if (ec || !fs::is_directory(state)) return false;
#ifdef _WIN32
            if (GetFileAttributesW(current.c_str()) & FILE_ATTRIBUTE_REPARSE_POINT) return false;
#endif
            if (!exclude.empty() && (fs::equivalent(current, exclude, ec) || ec)) return false;
        }
        if (create) fs::permissions(path, fs::perms::owner_all, fs::perm_options::replace, ec);
        return !ec;
    }
    static bool missing(const Path& file) {
        std::error_code ec;
        return std::filesystem::symlink_status(file, ec).type() == std::filesystem::file_type::not_found;
    }
    static bool ordinary(const Path& file) {
        namespace fs = std::filesystem;
#ifdef _WIN32
        if (GetFileAttributesW(file.c_str()) & FILE_ATTRIBUTE_REPARSE_POINT) return false;
#endif
        std::error_code ec;
        return fs::is_regular_file(fs::symlink_status(file, ec)) && !ec && fs::canonical(file, ec) == file && !ec &&
               fs::hard_link_count(file, ec) == 1 && !ec;
    }
    static bool same(const Path& file, std::string_view bytes) {
        std::error_code ec;
        if (!ordinary(file) || std::filesystem::file_size(file, ec) != bytes.size() || ec) return false;
        Alpha::IO::InputFile stream(file, Alpha::IO::binary);
        if (!stream) return false;
        char buffer[64 * 1024];
        while (!bytes.empty()) {
            const auto n = std::min(bytes.size(), sizeof buffer);
            if (!stream.read(buffer, std::size_t(n)) || std::string_view(buffer, n) != bytes.substr(0, n))
                return false;
            bytes.remove_prefix(n);
        }
        return stream.peek() == std::char_traits<char>::eof() && !stream.bad();
    }
    static Status store(const Path& file, std::string_view bytes) {
        using namespace Alpha::Engine;
        if (missing(file))
            if (auto s = writeDocumentFile(file, bytes); !s) return s;
        if (!same(file, bytes)) return fail("Local draft data conflict at " + utf8(file));
        return {};
    }
    static std::string id(std::string_view text) { return AssetFingerprint::hash(text); }
    Path index(const Path& path) const { return folder_ / (id(utf8(path)) + ".index"); }
    Path base(const Path& path, const Entry& e) const {
        return folder_ / (id(utf8(path)) + "-" + e.base + ".base");
    }
    Path draft(const Path& path, const Entry& e) const {
        return folder_ / (id(utf8(path)) + "-" + e.draft + ".draft");
    }
    std::string record(const Path& path, const Entry& e) const {
        return scope_ + e.base + e.draft + utf8(path);
    }
    static Result<std::string> reference(const Path& file) {
        namespace fs = std::filesystem;
        std::error_code ec;
        if (!ordinary(file) || fs::file_size(file, ec) > maxPath + header + 16 || ec)
            return Alpha::Engine::fail("Invalid draft index");
        return Alpha::Engine::readSaveFile(file);
    }
    void recover(const Path& file) {
        auto data = reference(file);
        if (!data || data->size() <= header || !data->starts_with(scope_)) return;
        const auto hashes = std::string_view(*data).substr(digestSize, 2 * digestSize);
        if (hashes.find_first_not_of("0123456789abcdef") != hashes.npos) return;
        const auto name = std::string_view(*data).substr(header);
        if (!validText(name)) return;
        Path path(std::u8string(name.begin(), name.end()));
        if (!valid(path) || utf8(path) != name || file != index(path)) return;
        Entry e{data->substr(digestSize, digestSize), data->substr(2 * digestSize, digestSize)};
        if (ordinary(base(path, e)) && ordinary(draft(path, e))) entries_.emplace(path, std::move(e));
    }
    bool current(const Path& path) const {
        const auto entry = entries_.find(path);
        if (entry == entries_.end()) return missing(index(path));
        auto data = reference(index(path));
        return data && *data == record(path, entry->second);
    }
    Status begin(const Path& path, Lock& lock) const {
        using Alpha::Engine::fail;
        if (folder_.empty() || !valid(path)) return fail("Invalid local draft path or workspace");
        if (!directory(folder_, true, root_)) return fail("Cannot open private draft folder outside the project");
        if (!lock.acquire(folder_.parent_path() / "writer.lock")) return fail("Local drafts are busy or unavailable");
        if (!current(path)) return fail("Local draft changed. Reopen " + utf8(path) + " before editing. Check " +
                                        utf8(folder_));
        return {};
    }
    static void cleanup(const Path& file) {
        std::error_code ec;
        if (ordinary(file)) std::filesystem::remove(file, ec);
    }
    Status forget(const Path& path, std::string_view bytes, bool applied) {
        auto it = entries_.find(path);
        const auto file = draft(path, it->second);
        std::error_code ec;
        if (!same(file, bytes) || !current(path) || (applied && !same(root_ / path, bytes)) ||
            !std::filesystem::remove(index(path), ec) || ec)
            return Alpha::Engine::fail("Cannot remove changed local draft at " + utf8(file));
        cleanup(file);
        cleanup(base(path, it->second));
        entries_.erase(it);
        return {};
    }

  public:
    void bind(const Path& root, const Path& editsFolder, std::string_view connection) {
        namespace fs = std::filesystem;
        *this = {};
        if (connection.empty() || !directory(root) || !editsFolder.is_absolute()) return;
        const auto relative = editsFolder.lexically_relative(root);
        if (!relative.empty() && *relative.begin() != "..") return;
        root_ = root;
        scope_ = id(utf8(root) + '\0' + std::string(connection));
        folder_ = editsFolder / "drafts" / scope_;
        if (!directory(folder_, false, root_)) return;
        std::error_code ec;
        using Iterator = fs::directory_iterator;
        for (Iterator it(folder_, ec); !ec && it != Iterator{}; it.increment(ec))
            if (it->path().extension() == ".index") recover(it->path());
    }
    bool empty() const { return entries_.empty(); }
    auto size() const { return entries_.size(); }
    bool contains(const Path& relative) const { return entries_.contains(relative); }
    // Capture just the immutable baseline, so the worker can check even a
    // large file without holding the editor's workspace mutex.
    struct Baseline {
        Path work;
        std::string original, saved;
        bool matches() const {
            if (!directory(work.parent_path()) || !ordinary(work)) return false;
            auto bytes = Alpha::Engine::readDocumentFile(work);
            if (!bytes) return false;
            const auto digest = id(*bytes);
            return digest == original || digest == saved;
        }
    };
    std::optional<Baseline> baseline(const Path& relative) const {
        const auto it = entries_.find(relative);
        if (it == entries_.end() || !current(relative)) return {};
        return Baseline{root_ / relative, it->second.base, it->second.draft};
    }
    std::vector<Path> paths() const {
        std::vector<Path> result;
        result.reserve(entries_.size());
        for (const auto& [path, entry] : entries_) result.push_back(path);
        return result;
    }
    Path location(const Path& relative) const {
        const auto it = entries_.find(relative);
        return it == entries_.end() ? Path{} : draft(relative, it->second);
    }
    Result<std::string> read(const Path& relative) const {
        using namespace Alpha::Engine;
        const auto it = entries_.find(relative);
        if (it == entries_.end()) return fail("No local draft");
        const auto file = draft(relative, it->second);
        if (!directory(folder_) || !current(relative) || !ordinary(file))
            return fail("Missing or changed local draft at " + utf8(file));
        auto bytes = readDocumentFile(file);
        if (!bytes || id(*bytes) != it->second.draft) return fail("Invalid local draft at " + utf8(file));
        return bytes;
    }
    Status write(const Path& relative, std::string_view expected, std::string_view after) {
        using namespace Alpha::Engine;
        Lock lock;
        if (auto s = begin(relative, lock); !s) return s;
        const auto it = entries_.find(relative);
        const bool first = it == entries_.end();
        const auto before = first ? root_ / relative : draft(relative, it->second);
        if ((first && !directory(before.parent_path())) || (!first && id(expected) != it->second.draft) ||
            !same(before, expected)) return fail("File changed before local save at " + utf8(before));
        if (expected == after) return {};
        const Entry next{first ? id(expected) : it->second.base, id(after)};
        if (first) {
            if (auto s = store(base(relative, next), expected); !s) return s;
        } else if (!ordinary(base(relative, next))) return fail("Missing original for " + utf8(before));
        if (auto s = store(draft(relative, next), after); !s) return s;
        if (!same(before, expected) || !current(relative)) return fail("Concurrent edit of " + utf8(before));
        if (auto s = writeSaveFile(index(relative), record(relative, next)); !s) return s;
        entries_.insert_or_assign(relative, next);
        if (!first) cleanup(before);
        return {};
    }
    Status apply(const Path& relative) {
        using namespace Alpha::Engine;
        namespace fs = std::filesystem;
        Lock lock;
        if (auto s = begin(relative, lock); !s) return s;
        if (!contains(relative)) return {};
        auto after = read(relative);
        if (!after) return fail(after.error());
        const auto file = root_ / relative;
        const auto recovery = utf8(location(relative));
        if (!directory(file.parent_path()) || !ordinary(file)) return fail("Unsafe destination. Draft at " + recovery);
        // A previous process may have exited after the atomic replace but
        // before removing the reference. Never write the document twice.
        if (!same(file, *after)) {
            const auto& e = entries_.find(relative)->second;
            const auto original = base(relative, e);
            if (!ordinary(original)) return fail("Missing original. Draft at " + recovery);
            const auto bytes = readDocumentFile(original);
            std::error_code ec;
            const auto mode = fs::status(file, ec).permissions();
            constexpr auto writers = fs::perms::owner_write | fs::perms::group_write | fs::perms::others_write;
            if (ec || mode == fs::perms::unknown || (mode & writers) == fs::perms::none)
                return fail("File is read-only. Draft at " + recovery);
            if (!bytes || id(*bytes) != e.base || !same(file, *bytes))
                return fail("Workspace file changed. Draft at " + recovery);
            if (auto s = writeDocumentFile(file, *after); !s) return fail(s.error() + ". Draft at " + recovery);
        }
        return forget(relative, *after, true);
    }
    Status discard(const Path& relative) {
        Lock lock;
        if (auto s = begin(relative, lock); !s) return s;
        if (!contains(relative)) return {};
        auto bytes = read(relative);
        if (!bytes) return Alpha::Engine::fail(bytes.error());
        return forget(relative, *bytes, false);
    }
};
} // namespace Editor::Vcs
