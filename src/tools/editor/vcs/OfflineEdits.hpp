#pragma once
#include "LocalArchive.hpp"
#include "EditAccess.hpp"
#include "DraftSession.hpp"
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
        Path draftHome;
    };
    inline static std::mutex mutex_;
    inline static Project active_;
    inline static EditAccess checkouts_;
    inline static DraftSession drafts_;
    inline static std::uint64_t appliedRevision_{};
    static void bind(Project p) {
        active_ = std::move(p);
        drafts_.bind(active_.root, active_.draftHome, active_.connection);
    }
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
        auto data = cache.empty() ? LocalArchive::draftHome() : cache;
        auto drafts = data.empty() ? Path{} : data / "AlphaEngine/perforce";
        return {canonical, folder, LocalArchive::connection(canonical), std::move(drafts)};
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
        bind({});
        exclusiveFiles_.clear();
    }
    static void cancelCheckouts() {
        std::scoped_lock guard(mutex_);
        checkouts_.cancel();
    }
    static void refreshAccess() {
        std::scoped_lock guard(mutex_);
        checkouts_.refresh();
        requestDraftChecks();
    }
    static bool checkingAccess() {
        std::scoped_lock guard(mutex_);
        return checkouts_.busy();
    }
    static std::string takeNotice() {
        std::unique_lock guard(mutex_, std::try_to_lock);
        if (!guard) return {};
        if (auto message = checkouts_.takeNotice(); !message.empty()) return message;
        return drafts_.takeNotice();
    }
    static bool sameWorkspace(const Path& root) {
        std::scoped_lock guard(mutex_);
        return active_.root == root && current();
    }
    static void protectUnavailable(const Path& root) {
        std::scoped_lock guard(mutex_);
        checkouts_.cancel();
        bind({root, {}, {}});
    }
  private:
    static Path key(const Path& file) {
        return file.is_absolute() ? file.lexically_relative(active_.root) : file;
    }
    static void requestDraftChecks() {
        if (configured())
            for (const auto& path : drafts_.paths()) checkouts_.watchDraft(utf8(path));
    }
    static Status promote(const Path& path, SaveState confirmed) {
        if (!drafts_.saved(path)) return {};
        if (auto s = drafts_.apply(path, confirmed); !s) return s;
        ++appliedRevision_;
        checkouts_.unwatchDraft(utf8(path));
        return {};
    }
    static void invalidateAccess(const Path& file) {
        const auto relative = key(file);
        if (!active_.root.empty() && valid(relative)) checkouts_.invalidate(utf8(relative));
    }
    static Status opened(const Path& file) {
        const auto relative = key(file);
        if (!valid(relative)) return Alpha::Engine::fail("Invalid checkout path");
        if (auto s = rememberExclusive(active_.root, relative, false); !s) {
            invalidateAccess(file);
            return s;
        }
        checkouts_.opened(utf8(relative));
        return promote(relative, SaveState::Open);
    }
    static Status remember(const SaveCheckout& file) {
        if (file.state == SaveState::Offline || (file.state == SaveState::Blocked && !file.exclusive)) return {};
        const auto path = Editor::pathFromUtf8(file.path);
        if (auto s = rememberExclusive(active_.root, path, file.state == SaveState::Blocked); !s) return s;
        if (file.state == SaveState::Untracked || (file.state == SaveState::Open && !file.added))
            return promote(path, file.state);
        return {};
    }
    static Status permission(const Path& relative, std::unique_lock<std::mutex>& guard) {
        using Alpha::Engine::fail;
        if (!current()) return fail("Perforce read-only. Workspace changed. Refresh before editing.");
        if (drafts_.saved(relative)) return fail("Check out and apply the local draft before modifying the workspace.");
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
        if (workspaceWritable(result.state)) return {};
        return fail("Perforce read-only. " + path + " / " +
                    (result.message.empty() ? "Check out this file before editing." : result.message));
    }

  public:
    static bool workspaceWritable(SaveState state) {
        return state == SaveState::Open || state == SaveState::Untracked || state == SaveState::Unbound;
    }
    static void invalidate(const Path& file) {
        std::scoped_lock guard(mutex_);
        invalidateAccess(file);
    }
    static void invalidate(std::span<const std::string> paths) {
        std::scoped_lock guard(mutex_);
        for (const auto& path : paths) invalidateAccess(Editor::pathFromUtf8(path));
    }
    static Status confirmOpened(const Path& file) {
        std::scoped_lock guard(mutex_);
        if (!current()) return Alpha::Engine::fail("Workspace changed during checkout");
        return opened(file);
    }
    static std::stop_token sessionToken() {
        std::scoped_lock guard(mutex_);
        return checkouts_.token();
    }
    // Both manual and automatic checkout reserve their paths before issuing
    // a command. Rebinding cancels the old session and releases all claims.
    class CheckoutBatch {
        std::stop_token session_;
        std::vector<std::string> names_;
      public:
        explicit CheckoutBatch(std::stop_token session) : session_(session) {}
        CheckoutBatch(const CheckoutBatch&) = delete;
        CheckoutBatch& operator=(const CheckoutBatch&) = delete;
        ~CheckoutBatch() {
            if (names_.empty()) return;
            std::scoped_lock guard(mutex_);
            if (!session_.stop_requested())
                for (const auto& path : names_) checkouts_.release(path);
        }
        bool claim(const std::string& path) {
            std::scoped_lock guard(mutex_);
            if (session_.stop_requested() || !checkouts_.claim(path)) return false;
            names_.push_back(path);
            return true;
        }
        std::optional<LocalDrafts::Baseline> draft(const std::string& path) {
            std::scoped_lock guard(mutex_);
            if (session_.stop_requested() || checkouts_.opening(path) || drafts_.empty()) return {};
            auto base = drafts_.baseline(Editor::pathFromUtf8(path));
            if (!base || !checkouts_.claim(path)) return {};
            names_.push_back(path);
            return base;
        }
    };
    static Status confirmOpened(std::span<const std::string> paths, const Path& root, std::stop_token session) {
        std::scoped_lock guard(mutex_);
        if (session.stop_requested() || root != active_.root || !current())
            return Alpha::Engine::fail("Workspace changed during checkout");
        Status result;
        for (const auto& path : paths)
            if (auto s = opened(Editor::pathFromUtf8(path)); !s && result) result = std::move(s);
        return result;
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
        if (!checkouts_.known(path) && !drafts_.saved(relative)) {
            std::error_code ec;
            auto status = std::filesystem::symlink_status(active_.root / relative, ec);
            if (status.type() == std::filesystem::file_type::not_found)
                return {path, SaveState::Untracked};
            if (ec || !std::filesystem::is_regular_file(status))
                return {path, SaveState::Blocked, "Expected a regular project file"};
        }
        auto result = drafts_.describe(relative, checkouts_.access(path, configured()));
        result.syncing = checkouts_.opening(path);
        // Headless imports and structural operations still need workspace rights.
        result.localSave = !startupCheck_ && !active_.draftHome.empty() &&
                           !workspaceWritable(result.state) &&
                           (result.state == SaveState::Draft || result.reason != AccessReason::Mapping);
        return result;
    }
    static bool editable(const SaveCheckout& info) { return info.localSave || workspaceWritable(info.state); }
    static bool editable(const Path& file) { return editable(access(file)); }
    static bool canDraft(const SaveCheckout& file) { return file.localSave && file.state != SaveState::Draft; }
    static bool draftMode(const Path& file) { return access(file).localSave; }
    static bool drafted(const Path& file) {
        std::scoped_lock guard(mutex_);
        return !drafts_.empty() && drafts_.saved(key(file));
    }
    static Path draftLocation(const Path& file) {
        std::scoped_lock guard(mutex_);
        return drafts_.location(key(file));
    }
    static auto draftCount() {
        std::scoped_lock guard(mutex_);
        return drafts_.size();
    }
    static auto appliedRevision() {
        std::scoped_lock guard(mutex_);
        return appliedRevision_;
    }
    static auto draftRevision() {
        std::scoped_lock guard(mutex_);
        return drafts_.revision();
    }
    static auto draftPaths() {
        std::scoped_lock guard(mutex_);
        return drafts_.paths();
    }
    static Result<std::string> read(const Path& file) {
        {
            std::scoped_lock guard(mutex_);
            if (!drafts_.empty()) {
                const auto relative = key(file);
                if (drafts_.saved(relative)) return drafts_.read(relative);
            }
        }
        return Alpha::Engine::readDocumentFile(file);
    }
    static Status saveDrafts(std::span<DraftSession::Update> batch) {
        using Alpha::Engine::fail;
        std::scoped_lock guard(mutex_);
        if (!current() || startupCheck_ || active_.draftHome.empty())
            return fail("Check the Perforce workspace and local storage before saving.");
        for (auto& item : batch) {
            item.path = key(item.path);
            if (!valid(item.path)) return fail("Invalid local draft target.");
            if (!drafts_.saved(item.path) && checkouts_.access(utf8(item.path), configured()).reason == AccessReason::Mapping)
                return fail("Check the Perforce mapping before saving this file.");
        }
        auto result = drafts_.save(batch);
        if (configured())
            for (const auto& item : batch)
                if (drafts_.saved(item.path)) checkouts_.watchDraft(utf8(item.path));
        return result;
    }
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
        requestDraftChecks();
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
            bind({});
            return false;
        }
        bind(std::move(p));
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
            bind({});
            return {};
        }
        if (!safeDirectory(p.folder, true)) return fail("Cannot create private Perforce edits folder");
        for (const auto& file : exclusiveFiles_) {
            auto relative = file.lexically_relative(p.root);
            if (relative.empty() || *relative.begin() == "..") continue;
            if (auto s = capture(lock(p, relative), utf8(relative)); !s) return s;
        }
        if (auto s = capture(marker, utf8(p.root)); !s) return s;
        bind(std::move(p));
        return {};
    }
    static Status exclusive(const Path& root, const Path& file, bool locked) {
        std::scoped_lock guard(mutex_);
        if (locked && active_.root == root) invalidateAccess(file);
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
        if (draftMode(file)) {
            DraftSession::Update update{file, original, after};
            return saveDrafts({&update, 1});
        }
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
