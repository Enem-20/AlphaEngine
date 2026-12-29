#pragma once
#include "LocalArchive.hpp"
#include "EditAccess.hpp"
#include "../core/ToolProcess.hpp"
#include <fstream>
#include <mutex>
#include <set>
#include <vector>

namespace Editor::Vcs {
// The editor has one active workspace. Its binding and local originals live
// outside the working tree and the evictable cache of server revisions.
class OfflineEdits {
    using Path = std::filesystem::path;
    using Perms = std::filesystem::perms;
    struct Project {
        Path root, folder;
        std::string connection;
    };
    inline static std::mutex mutex_;
    inline static Project active_;
    inline static EditAccess checkouts_;
    using Check = Result<std::vector<SaveCheckout>> (*)(const Path&, std::span<const std::string>);
    inline static Check startupCheck_{};
    inline static std::set<Path> exclusiveFiles_;
    struct Modified {
        Path file;
        Perms permissions;
        std::string original;
        Path pointer;
        std::string record;
    };
    std::vector<Modified> modified_;

    static std::string utf8(const Path& path) {
        auto raw = path.generic_u8string();
        return {raw.begin(), raw.end()};
    }
    static Project project(const Path& root, const Path& cache) {
        namespace fs = std::filesystem;
        std::error_code ec;
        if (root.empty()) return {};
        auto canonical = fs::canonical(root, ec);
        if (ec || !fs::is_directory(canonical, ec) || ec) return {};
        const auto archive = cache.empty() ? LocalArchive(canonical) : LocalArchive(canonical, cache);
        if (archive.folder().empty()) return {};
        auto folder = archive.folder() / "edits";
        auto relative = folder.lexically_relative(canonical);
        if (!relative.empty() && *relative.begin() != "..") return {};
        return {canonical, folder, LocalArchive::connection(canonical)};
    }
    static bool ordinary(const Path& file) {
        namespace fs = std::filesystem;
        std::error_code ec;
        return fs::is_regular_file(fs::symlink_status(file, ec)) && !ec && fs::canonical(file, ec) == file && !ec &&
               fs::hard_link_count(file, ec) == 1 && !ec;
    }
    static bool safeDirectory(const Path& folder, bool create) {
        namespace fs = std::filesystem;
        std::error_code ec;
        if (!folder.is_absolute()) return false;
        auto current = folder.root_path();
        for (const auto& step : folder.relative_path()) {
            current /= step;
            if (step == "." || step == "..") return false;
            if (create && !fs::exists(current, ec)) fs::create_directory(current, ec);
            if (ec || !fs::is_directory(fs::symlink_status(current, ec)) || ec) return false;
        }
        if (create) {
            fs::permissions(folder, Perms::owner_all, fs::perm_options::replace, ec);
            if (ec) return false;
        }
        return true;
    }
    static bool exists(const Path& file) {
        std::error_code ec;
        return std::filesystem::symlink_status(file, ec).type() != std::filesystem::file_type::not_found;
    }
    static bool equal(const Path& path, std::string_view bytes) {
        std::error_code ec;
        if (!ordinary(path) || std::filesystem::file_size(path, ec) != bytes.size() || ec) return false;
        std::ifstream stream(path, std::ios::binary);
        if (!stream) return false;
        char block[64 * 1024];
        while (!bytes.empty()) {
            auto count = std::min(bytes.size(), sizeof block);
            if (!stream.read(block, std::streamsize(count)) || std::string_view(block, count) != bytes.substr(0, count))
                return false;
            bytes.remove_prefix(count);
        }
        return stream.peek() == std::char_traits<char>::eof() && !stream.bad();
    }
    static Status capture(const Path& path, std::string_view bytes) {
        using namespace Alpha::Engine;
        if (!exists(path))
            if (auto s = createDocumentFile(path, bytes); !s) return s;
        if (!equal(path, bytes)) return fail("Perforce offline snapshot conflict");
        return {};
    }
    static bool optedIn(const Project& p) {
        return safeDirectory(p.folder, false) && equal(p.folder / "enabled", utf8(p.root));
    }
    static bool current() {
        return !active_.root.empty() && !active_.connection.empty() &&
               LocalArchive::connection(active_.root) == active_.connection && optedIn(active_);
    }
    static bool configured() {
        return !active_.root.empty() && active_.root == checkouts_.root;
    }
    static Path lock(const Project& p, const Path& relative) {
        return p.folder / (AssetFingerprint::hash(utf8(relative)) + ".exclusive");
    }
    static bool valid(const Path& relative) {
        if (relative.empty() || relative.has_root_path() || !relative.has_filename()) return false;
        for (const auto& part : relative)
            if (part == ".." || part == "." || part == ".git") return false;
        return true;
    }
    static std::string record(const Project& p, const std::string& id, const std::string& digest) {
        return digest + AssetFingerprint::hash(utf8(p.root) + id + digest);
    }
    static bool writable(Perms mode) {
        return (mode & (Perms::owner_write | Perms::group_write | Perms::others_write)) != Perms::none;
    }
    static Status checkLock(const Project& p, const Path& relative) {
        if (exclusiveFiles_.contains(p.root / relative) || exists(lock(p, relative)))
            return Alpha::Engine::fail("Exclusive Perforce file (+l). Check out and refresh Perforce status first.");
        return {};
    }
    static void publish(const Modified& entry) {
        if (!safeDirectory(entry.pointer.parent_path(), false) || (exists(entry.pointer) && !ordinary(entry.pointer)))
            return;
        (void)Alpha::Engine::writeDocumentFile(entry.pointer, entry.record);
    }

  public:
    OfflineEdits() = default;
    OfflineEdits(const OfflineEdits&) = delete;
    OfflineEdits& operator=(const OfflineEdits&) = delete;
    ~OfflineEdits() {
        // A failed multi-file operation rolls back the contents first. Do
        // not chmod a replacement supplied by a concurrent external writer.
        for (auto& entry : modified_) {
            if (!ordinary(entry.file)) continue;
            auto bytes = AssetFingerprint::read(entry.file);
            if (!bytes || bytes->digest != entry.original) continue;
            std::error_code ec;
            std::filesystem::permissions(entry.file, entry.permissions, std::filesystem::perm_options::replace, ec);
        }
    }
    static bool active() {
        std::scoped_lock guard(mutex_);
        return !active_.root.empty();
    }
    static bool bound(const Path& root) {
        std::scoped_lock guard(mutex_);
        if (active_.root.empty() || root.empty()) return false;
        if (root == active_.root) return true;
        std::error_code ec;
        return std::filesystem::canonical(root, ec) == active_.root && !ec;
    }
    static void release() {
        std::scoped_lock guard(mutex_);
        checkouts_.cancel();
        startupCheck_ = nullptr;
        active_ = {};
        exclusiveFiles_.clear();
    }
    static void cancelCheckouts() {
        std::scoped_lock guard(mutex_);
        checkouts_.cancel();
    }
    static void refreshAccess() {
        std::scoped_lock guard(mutex_);
        checkouts_.refresh();
    }
    static bool checkingAccess() {
        std::scoped_lock guard(mutex_);
        return checkouts_.busy();
    }
    static std::string takeNotice() {
        std::unique_lock guard(mutex_, std::try_to_lock);
        return guard ? checkouts_.takeNotice() : std::string{};
    }
    static bool sameWorkspace(const Path& root) {
        std::scoped_lock guard(mutex_);
        return active_.root == root && current();
    }
    static void protectUnavailable(const Path& root) {
        std::scoped_lock guard(mutex_);
        checkouts_.cancel();
        active_ = {root, {}, {}};
    }
  private:
    static Path key(const Path& file) {
        return file.is_absolute() ? file.lexically_relative(active_.root) : file;
    }
    static void changeAccess(const Path& file, bool opened) {
        if (active_.root.empty()) return;
        const auto relative = key(file);
        if (!valid(relative)) return;
        if (!opened) return checkouts_.invalidate(utf8(relative));
        if (auto s = rememberExclusive(active_.root, relative, false); s)
            checkouts_.opened(utf8(relative));
        else
            checkouts_.invalidate(utf8(relative));
    }
    static Status remember(const SaveCheckout& file) {
        if (file.state == SaveState::Offline || (file.state == SaveState::Blocked && !file.exclusive)) return {};
        return rememberExclusive(active_.root, Editor::pathFromUtf8(file.path), file.state == SaveState::Blocked);
    }
    static Status permission(const Path& relative, std::unique_lock<std::mutex>& guard) {
        using Alpha::Engine::fail;
        if (!current()) return fail("Perforce read-only. Workspace changed. Refresh before editing.");
        const auto path = utf8(relative);
        auto result = checkouts_.access(path, configured());
        if (startupCheck_ && !configured() && result.state == SaveState::Checking) {
            const auto check = startupCheck_;
            const auto root = active_.root;
            const auto token = checkouts_.token();
            guard.unlock();
            auto response = check(root, {&path, 1});
            guard.lock();
            if (token.stop_requested() || !current()) return fail("Perforce read-only. Workspace changed.");
            if (!response || response->size() != 1 || response->front().path != path)
                return fail("Perforce read-only. Cannot verify edit access.");
            result = response->front();
            if (auto s = remember(result); !s) return s;
        }
        if (allowed(result.state)) return {};
        return fail("Perforce read-only. " + path + " / " +
                    (result.message.empty() ? "Check out this file before editing." : result.message));
    }

  public:
    static bool allowed(SaveState state) {
        return state == SaveState::Open || state == SaveState::Untracked || state == SaveState::Unbound;
    }
    static void invalidate(const Path& file) {
        std::scoped_lock guard(mutex_);
        changeAccess(file, false);
    }
    static void invalidate(std::span<const std::string> paths) {
        std::scoped_lock guard(mutex_);
        for (const auto& path : paths) changeAccess(Editor::pathFromUtf8(path), false);
    }
    static void confirmOpened(const Path& file) {
        std::scoped_lock guard(mutex_);
        if (current()) changeAccess(file, true);
    }
    static void confirmOpened(std::span<const std::string> paths) {
        std::scoped_lock guard(mutex_);
        if (current())
            for (const auto& path : paths) changeAccess(Editor::pathFromUtf8(path), true);
    }
    static SaveCheckout access(const Path& file) {
        std::scoped_lock guard(mutex_);
        if (active_.root.empty() || file.empty()) return {{}, SaveState::Unbound};
        const auto relative = key(file);
        if (!valid(relative)) return {{}, SaveState::Blocked, "File outside the Perforce project", false,
                                      AccessReason::Mapping};
        const auto path = utf8(relative);
        if (active_.connection.empty())
            return {path, SaveState::Blocked, "Perforce settings or user cache unavailable. Open Setup.", false,
                    AccessReason::Mapping};
        if (!checkouts_.known(path)) {
            std::error_code ec;
            auto status = std::filesystem::symlink_status(active_.root / relative, ec);
            if (status.type() == std::filesystem::file_type::not_found)
                return {path, SaveState::Untracked};
            if (ec || !std::filesystem::is_regular_file(status))
                return {path, SaveState::Blocked, "Expected a regular project file"};
        }
        return checkouts_.access(path, configured());
    }
    static bool editable(const Path& file) { return allowed(access(file).state); }
    static void preview(const Path& file) { (void)access(file); }
    static void startupCheck(Check check) {
        std::scoped_lock guard(mutex_);
        startupCheck_ = check;
    }
    static std::jthread startAccess(const Path& root, auto execute) {
        std::scoped_lock guard(mutex_);
        startupCheck_ = nullptr;
        checkouts_.cancel();
        checkouts_.root = root;
        return std::jthread([run = std::move(execute)](std::stop_token stop) mutable {
            std::stop_callback cancel(stop, [] { cancelCheckouts(); });
            checkouts_.run(mutex_, stop, current, run, remember);
            std::scoped_lock lock(mutex_);
            checkouts_.root.clear();
        });
    }
    // A local original is not a depot revision. Its source may since have
    // been removed. Never resolve a path from the contents of a cache file.
    static Result<std::string> original(const Path& root, const Path& relative, const Path& cache = {}) {
        using namespace Alpha::Engine;
        if (!valid(relative)) return fail("Invalid original path");
        auto p = project(root, cache);
        auto path = utf8(relative);
        auto id = AssetFingerprint::hash(path);
        auto pointer = p.folder / (id + ".current");
        std::error_code ec;
        if (!safeDirectory(p.folder, false) || !equal(p.folder / (id + ".path"), path) || !ordinary(pointer) ||
            std::filesystem::file_size(pointer, ec) != 32 || ec)
            return fail("No local original for this file");
        auto saved = readDocumentFile(pointer);
        if (!saved || saved->size() != 32 || saved->find_first_not_of("0123456789abcdef") != std::string::npos)
            return fail("Invalid local original reference");
        auto digest = saved->substr(0, 16);
        if (*saved != record(p, id, digest)) return fail("Local original belongs to a different file or workspace");
        auto blob = p.folder / (id + "-" + digest + ".original");
        if (!ordinary(blob)) return fail("Missing local original");
        auto data = readDocumentFile(blob);
        if (!data || AssetFingerprint::hash(*data) != digest) return fail("Local original is incomplete");
        return data;
    }
    static bool enabled(const Path& root, const Path& cache = {}) {
        std::scoped_lock guard(mutex_);
        startupCheck_ = nullptr;
        checkouts_.cancel();
        auto p = project(root, cache);
        if (!optedIn(p)) {
            active_ = {};
            return false;
        }
        active_ = std::move(p);
        return true;
    }
    static Status set(const Path& root, bool on, const Path& cache = {}) {
        using namespace Alpha::Engine;
        namespace fs = std::filesystem;
        std::scoped_lock guard(mutex_);
        startupCheck_ = nullptr;
        auto p = project(root, cache);
        if (p.folder.empty()) return fail("Choose a project and a user cache outside it");
        auto marker = p.folder / "enabled";
        checkouts_.cancel();
        if (!on) {
            std::error_code ec;
            if (exists(marker) && (!optedIn(p) || !fs::remove(marker, ec) || ec))
                return fail("Cannot remove Perforce workspace binding");
            active_ = {};
            return {};
        }
        if (!safeDirectory(p.folder, true)) return fail("Cannot create private Perforce edits folder");
        for (const auto& file : exclusiveFiles_) {
            auto relative = file.lexically_relative(p.root);
            if (relative.empty() || *relative.begin() == "..") continue;
            if (auto s = capture(lock(p, relative), utf8(relative)); !s) return s;
        }
        if (auto s = capture(marker, utf8(p.root)); !s) return s;
        active_ = std::move(p);
        return {};
    }
    static Status exclusive(const Path& root, const Path& file, bool locked) {
        std::scoped_lock guard(mutex_);
        if (locked && active_.root == root) changeAccess(file, false);
        return rememberExclusive(root, file, locked);
    }
  private:
    static Status rememberExclusive(const Path& root, const Path& file, bool locked) {
        using namespace Alpha::Engine;
        namespace fs = std::filesystem;
        auto relative = file.is_absolute() ? file.lexically_relative(root) : file;
        if (!valid(relative)) return fail("Invalid Perforce path");
        if (locked)
            exclusiveFiles_.insert(root / relative);
        else
            exclusiveFiles_.erase(root / relative);
        if (active_.root.empty() || root != active_.root) return {};
        if (!safeDirectory(active_.folder, false)) return fail("Missing Perforce offline cache");
        auto marker = lock(active_, relative);
        if (locked) return capture(marker, utf8(relative));
        std::error_code ec;
        if (exists(marker) && (!equal(marker, utf8(relative)) || !fs::remove(marker, ec) || ec))
            return fail("Perforce lock metadata changed on disk");
        return {};
    }
  public:
    // A destination can be absent locally yet still be locked in the depot.
    static Status checkTarget(const Path& root, const Path& file) {
        std::unique_lock guard(mutex_);
        if (active_.root != root) return Alpha::Engine::fail("Perforce workspace changed. Refresh before editing.");
        auto relative = file.lexically_relative(root);
        if (!valid(relative) || file != root / relative) return Alpha::Engine::fail("Invalid Perforce path");
        std::error_code ec;
        if (std::filesystem::is_regular_file(std::filesystem::symlink_status(file, ec)))
            if (auto s = permission(relative, guard); !s) return s;
        return checkLock(active_, relative);
    }
    Status prepare(const Path& file, std::string_view original) {
        using namespace Alpha::Engine;
        namespace fs = std::filesystem;
        std::unique_lock guard(mutex_);
        const auto p = active_;
        std::error_code ec;
        if (p.root.empty()) {
            auto status = fs::symlink_status(file, ec);
            if (!ec && fs::is_regular_file(status) && status.permissions() != Perms::unknown &&
                !writable(status.permissions()))
                return fail("Read-only file. Check file permissions before saving.");
            return {};
        }
        auto absolute = fs::absolute(file, ec);
        auto relative = absolute.lexically_relative(p.root);
        if (ec || !valid(relative) || absolute != absolute.lexically_normal() || !ordinary(absolute))
            return fail("Offline edit requires a regular project file without links");
        auto mode = fs::status(absolute, ec).permissions();
        if (ec || mode == Perms::unknown) return fail("Cannot check file permissions");
        if (auto s = permission(relative, guard); !s) return s;
        if (auto s = checkLock(p, relative); !s) return s;
        const auto session = checkouts_.token();
        if (writable(mode)) return {};
        // Do not hold the workspace mutex while copying or validating image/model data.
        guard.unlock();
        if (!optedIn(p)) return fail("Perforce workspace unavailable. Refresh status before saving.");
        if (!equal(absolute, original)) return fail("File changed before offline edit");
        auto path = utf8(relative);
        auto id = AssetFingerprint::hash(path);
        auto contents = AssetFingerprint::hash(original);
        auto blob = p.folder / (id + "-" + contents + ".original");
        auto pointer = p.folder / (id + ".current");
        if (exists(pointer) && (!ordinary(pointer) || !writable(fs::status(pointer, ec).permissions()) || ec))
            return fail("Invalid local original reference");
        if (auto s = capture(p.folder / (id + ".path"), path); !s) return s;
        if (auto s = capture(blob, original); !s) return s;
        if (!equal(absolute, original)) return fail("File changed before offline edit");
        guard.lock();
        if (p.root != active_.root || p.folder != active_.folder || session.stop_requested())
            return fail("Perforce workspace changed. Refresh before editing.");
        if (!startupCheck_)
            if (auto s = permission(relative, guard); !s) return s;
        if (auto s = checkLock(p, relative); !s) return s;
        if (!ordinary(absolute) || fs::status(absolute, ec).permissions() != mode || ec)
            return fail("File changed before offline edit");
        fs::permissions(absolute, Perms::owner_write, fs::perm_options::add, ec);
        if (ec) return fail("Cannot enable offline writing");
        modified_.push_back({absolute, mode, contents, pointer, record(p, id, contents)});
        return {};
    }
    void commit() {
        // Only a successful transaction advances Original. A subsequent
        // writable save has no new snapshot and retains the initial one.
        for (const auto& entry : modified_)
            publish(entry);
        modified_.clear();
    }
    // If a filesystem error interrupts deletion, keep the originals of the
    // files already removed. The destructor restores permissions on survivors.
    void commitRemoved() {
        for (const auto& entry : modified_)
            if (!exists(entry.file)) publish(entry);
    }
    static Status write(const Path& file, std::string_view original, std::string_view after) {
        OfflineEdits guard;
        const bool unchanged = original == after && active();
        if (!unchanged)
            if (auto s = guard.prepare(file, original); !s) return s;
        if (active() && !equal(file, original)) return Alpha::Engine::fail("File changed before save");
        if (unchanged) return {};
        auto status = Alpha::Engine::writeDocumentFile(file, after);
        if (status) guard.commit();
        return status;
    }
};
} // namespace Editor::Vcs
