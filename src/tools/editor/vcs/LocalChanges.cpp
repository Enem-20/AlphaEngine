#include "LocalChanges.hpp"
#include "../core/FileStamp.hpp"
#include "../core/Utf8.hpp"
#include <Alpha/Contracts/IO.hpp>
#include <Alpha/Engine/SaveFile.hpp>
#include <chrono>
#include <condition_variable>
#include <map>
#include <mutex>
#include <set>

namespace Editor::Vcs {
namespace {
namespace fs = std::filesystem;
using Alpha::Engine::fail;
using Path = fs::path;
constexpr unsigned fileLimit = 150000;
constexpr std::size_t byteLimit = 32u << 20;
constexpr std::string_view baselineName = "worktree-v1";
constexpr auto cancelled = "Local scan cancelled";

// Startup and the version panel own independent workers. Hold the lease from
// the first baseline read through publication, including the pending archive.
// The shared mutex itself is never held during I/O or scanning.
class ScanLease {
    struct Registry {
        std::mutex mutex;
        std::condition_variable_any ready;
        std::set<Path> busy;
    };
    static Registry& registry() {
        static Registry value;
        return value;
    }
    const Path& folder_;
    bool held_{};

  public:
    ScanLease(const Path& folder, std::stop_token stop) : folder_(folder) {
        auto& r = registry();
        std::unique_lock lock(r.mutex);
        if (r.ready.wait(lock, stop, [&] { return !r.busy.contains(folder_); }) && !stop.stop_requested()) {
            r.busy.insert(folder_);
            held_ = true;
        }
    }
    ScanLease(const ScanLease&) = delete;
    ScanLease& operator=(const ScanLease&) = delete;
    explicit operator bool() const { return held_; }
    ~ScanLease() {
        if (!held_) return;
        auto& r = registry();
        {
            std::scoped_lock lock(r.mutex);
            r.busy.erase(folder_);
        }
        r.ready.notify_all();
    }
};

struct Stamp {
    std::int64_t time{};
    std::uintmax_t size{};
    std::string digest;
    bool same(const Stamp& other) const {
        if (size != other.size) return false;
        if (!digest.empty() && !other.digest.empty()) return digest == other.digest;
        return time == other.time;
    }
};

using Files = std::map<std::string, Stamp, std::less<>>;
struct Baseline {
    Snapshot server;
    Files files;
};

// The SDK saves atomically through <name>.tmp-<pid>-<serial>. Never add a
// transient file to the initial baseline and report it as a later deletion.
bool temporarySave(std::string_view name) {
    const auto marker = name.rfind(".tmp-");
    if (marker == name.npos) return false;
    name.remove_prefix(marker + 5);
    auto dash = name.find('-');
    auto digits = [](std::string_view text) {
        return !text.empty() && text.find_first_not_of("0123456789") == text.npos;
    };
    return dash != name.npos && digits(name.substr(0, dash)) && digits(name.substr(dash + 1));
}

bool eligible(std::string_view name) {
    if (name.empty() || name == "." || name == ".." || name.contains("...") || name.find_first_of("\\:") != name.npos)
        return false;
    auto text = name;
    char32_t cp{};
    while (!text.empty())
        if (!Utf8::next(text, cp) || cp < 32) return false;
    std::string lower(name);
    for (auto& c : lower)
        if (c >= 'A' && c <= 'Z') c = char(c - 'A' + 'a');
    for (auto reserved :
         {".git",    ".hg",   ".svn",       ".p4config",  ".p4tickets", ".p4trust",     ".env",   ".cache",
          "cache",   "build", "cmakefiles", "backups",    "external",   "node_modules", ".codex", ".codex-attachments",
          ".agents", ".idea", ".vs",        "__pycache__"})
        if (lower == reserved) return false;
    return !lower.starts_with("cmake-build-") && !lower.starts_with("build-") && !lower.starts_with(".env.") &&
           !lower.ends_with('~') && !lower.ends_with(".swp");
}

bool safeName(std::string_view path) {
    while (true) {
        auto separator = path.find('/');
        if (!eligible(path.substr(0, separator))) return false;
        if (separator == path.npos) return true;
        path.remove_prefix(separator + 1);
    }
}

struct Worktree {
    Files files;
    std::set<std::string, std::less<>> blocked;

    bool hidden(std::string_view path) const {
        if (blocked.empty()) return false;
        while (!blocked.contains(path)) {
            auto separator = path.rfind('/');
            if (separator == path.npos) return false;
            path = path.substr(0, separator);
        }
        return true;
    }

    Status scan(const Path& root, const Files* baseline, std::stop_token stop) {
        if (stop.stop_requested()) return fail(cancelled);
        std::error_code ec;
        if (!fs::is_directory(fs::symlink_status(root, ec)) || ec) return fail("Cannot inspect workspace");
        const auto config = ProjectConfig::name().generic_u8string();
        if (config != u8".p4config") blocked.emplace(config.begin(), config.end());
        std::size_t bytes = 0;
        using Walk = fs::recursive_directory_iterator;
        for (Walk it(root, ec); !ec && it != Walk{}; it.increment(ec)) {
            if (stop.stop_requested()) return fail(cancelled);
            auto filename = it->path().filename().generic_u8string();
            const std::string_view name{reinterpret_cast<const char*>(filename.data()), filename.size()};
            if (filename == config || !eligible(name) || temporarySave(name)) {
                it.disable_recursion_pending();
                continue;
            }
            auto state = it->symlink_status(ec);
            if (ec) break;
            bool linked = fs::is_symlink(state);
#ifdef _WIN32
            const auto attributes = GetFileAttributesW(it->path().c_str());
            if (attributes == INVALID_FILE_ATTRIBUTES) return fail("Cannot inspect workspace attributes");
            linked |= bool(attributes & FILE_ATTRIBUTE_REPARSE_POINT);
#endif
            if (!linked && fs::is_directory(state)) continue;
            const auto path = it->path().lexically_relative(root).generic_u8string();
            std::string key(path.begin(), path.end());
            bytes += key.size() + 64;
            if (bytes > byteLimit || files.size() + blocked.size() >= fileLimit)
                return fail("Workspace exceeds the local change index limit");
            if (linked || !fs::is_regular_file(state)) {
                it.disable_recursion_pending();
                blocked.insert(std::move(key));
                continue;
            }
            Stamp current;
            current.size = it->file_size(ec);
            if (ec) break;
            current.time = fileStamp(it->path(), ec).time_since_epoch().count();
            if (ec) break;
            files.emplace(std::move(key), std::move(current));
        }
        // A partial scan must never be interpreted as a set of deletions.
        if (ec) return fail("Local scan incomplete. Check workspace permissions and refresh.");

        // Hash retimed small files and recheck coarse timestamps. Subsequent
        // scans of untouched files normally only need metadata.
        std::uintmax_t remaining = 16u << 20;
        for (auto& [key, stamp] : files) {
            if (stop.stop_requested()) return fail(cancelled);
            if (stamp.size > remaining || stamp.size > (256u << 10)) continue;
            if (baseline) {
                auto found = baseline->find(key);
                if (found == baseline->end() || found->second.size != stamp.size || found->second.digest.empty())
                    continue;
                constexpr auto ticks =
                    std::chrono::duration_cast<fs::file_time_type::duration>(std::chrono::seconds(1)).count();
                if (found->second.time == stamp.time && stamp.time % ticks != 0) continue;
            }
            remaining -= stamp.size;
            if (auto hash = AssetFingerprint::read(root / Path(std::u8string(key.begin(), key.end()))); hash)
                stamp.digest = std::move(hash->digest);
        }
        return {};
    }
};

class BaselineFile {
    Path file_;
    std::stop_token stop_;

  public:
    BaselineFile(const Path& directory, std::stop_token stop) : file_(directory / baselineName), stop_(stop) {}
    bool safe(const Path& root) const {
        std::error_code ec;
        auto folder = file_.parent_path();
        if (!folder.is_absolute() || folder != folder.lexically_normal()) return false;
        auto workspace = fs::canonical(root, ec);
        if (ec) return false;
        auto relative = folder.lexically_relative(workspace);
        if (!relative.empty() && *relative.begin() != "..") return false;
        auto current = folder.root_path();
        for (auto& part : folder.relative_path()) {
            current /= part;
            auto state = fs::symlink_status(current, ec);
            if (state.type() == fs::file_type::not_found) return true;
            if (ec || !fs::is_directory(state)) return false;
        }
        return true;
    }
    Status save(const Snapshot& server, const Files& files) const {
        if (server.changes.size() > fileLimit || server.branches.size() > fileLimit)
            return fail("Too many pending Perforce changes");
        Alpha::IO::Writer text;
        text << Alpha::IO::quoted(server.branch) << ' ' << server.changes.size() << ' ' << files.size() << ' '
             << server.branches.size() << '\n';
        for (auto& label : server.branches)
            text << Alpha::IO::quoted(label) << '\n';
        for (auto& c : server.changes) {
            if (stop_.stop_requested()) return fail(cancelled);
            text << Alpha::IO::quoted(c.path) << ' ' << Alpha::IO::quoted(c.status) << ' '
                 << Alpha::IO::quoted(c.from) << ' ' << Alpha::IO::quoted(c.changelist) << ' '
                 << c.staged << ' ' << c.unstaged << '\n';
        }
        for (auto& [key, stamp] : files) {
            if (stop_.stop_requested()) return fail(cancelled);
            text << Alpha::IO::quoted(key) << ' ' << stamp.time << ' ' << stamp.size << ' '
                 << Alpha::IO::quoted(stamp.digest) << '\n';
        }
        if (!text || text.view().size() > byteLimit) return fail("Perforce baseline too large");
        std::error_code ec;
        auto folder = file_.parent_path();
        fs::create_directories(folder, ec);
        if (ec || !fs::is_directory(fs::symlink_status(folder, ec)) || ec)
            return fail("Cannot create local change cache");
        fs::permissions(folder, fs::perms::owner_all, fs::perm_options::replace, ec);
        if (ec || fs::is_symlink(file_, ec)) return fail("Unsafe local change cache");
        auto digest = AssetFingerprint::hash(text.view());
        if (stop_.stop_requested()) return fail(cancelled);
        return Alpha::Engine::writeDocumentFile(file_, digest + std::move(text).str());
    }

    Result<bool> read(Baseline& baseline) const {
        std::error_code ec;
        const auto state = fs::symlink_status(file_, ec);
        if (state.type() == fs::file_type::not_found) return false;
        constexpr auto bad = "Local baseline unavailable. Checking the server.";
        if (ec || !fs::is_regular_file(state) || fs::file_size(file_, ec) > byteLimit + 16 || ec) return fail(bad);
        auto bytes = Alpha::Engine::readDocumentFile(file_);
        if (!bytes || bytes->size() < 16 ||
            bytes->compare(0, 16, AssetFingerprint::hash(std::string_view(*bytes).substr(16))))
            return fail(bad);
        Alpha::IO::Reader text(std::string_view(*bytes).substr(16));
        auto& server = baseline.server;
        server.provider = Provider::Perforce;
        unsigned changes{}, files{}, labels{};
        if (!(text >> Alpha::IO::quoted(server.branch) >> changes >> files >> labels) || changes > fileLimit ||
            files > fileLimit || labels > fileLimit)
            return fail(bad);
        for (unsigned i = 0; i < labels; ++i)
            if (!(text >> Alpha::IO::quoted(server.branches.emplace_back()))) return fail(bad);
        for (unsigned i = 0; i < changes; ++i) {
            if (stop_.stop_requested()) return fail(cancelled);
            auto& c = server.changes.emplace_back();
            if (!(text >> Alpha::IO::quoted(c.path) >> Alpha::IO::quoted(c.status) >> Alpha::IO::quoted(c.from) >>
                  Alpha::IO::quoted(c.changelist) >> c.staged >> c.unstaged))
                return fail(bad);
        }
        for (unsigned i = 0; i < files; ++i) {
            if (stop_.stop_requested()) return fail(cancelled);
            std::string path;
            Stamp stamp;
            if (!(text >> Alpha::IO::quoted(path) >> stamp.time >> stamp.size >> Alpha::IO::quoted(stamp.digest)) ||
                !safeName(path))
                return fail(bad);
            // save() emits sorted paths. An end hint avoids searching the tree for each record.
            baseline.files.emplace_hint(baseline.files.end(), std::move(path), std::move(stamp));
            if (baseline.files.size() != i + 1) return fail(bad);
        }
        if (!text.atEnd()) return fail(bad);
        return true;
    }
};

Result<Snapshot> compare(Baseline& base, const Worktree& tree, bool initialized, std::stop_token stop) {
    Snapshot result{Provider::Perforce, base.server.branch};
    result.branches = std::move(base.server.branches);
    std::map<std::string, Change> pending;
    for (auto& c : base.server.changes) {
        if (stop.stop_requested()) return fail(cancelled);
        if (!safeName(c.path) || tree.hidden(c.path) || (!c.from.empty() && !safeName(c.from))) continue;
        c.stamp.clear(); // Never reuse a server execution stamp offline.
        if (!c.staged) c.unstaged = true;
        auto key = c.path;
        pending.insert_or_assign(std::move(key), std::move(c));
    }
    auto mark = [&](const std::string& file, std::string_view status) {
        auto& c = pending[file];
        if (c.status == "add" && !c.staged && status == "delete") {
            pending.erase(file);
            return;
        }
        if (status == "add" && c.status == "delete") status = "edit";
        if (status != "edit" || c.status != "add") c.status = status;
        c.unstaged = true;
        c.path = file;
    };
    for (auto& [path, stamp] : base.files) {
        if (stop.stop_requested()) return fail(cancelled);
        auto now = tree.files.find(path);
        if (now == tree.files.end()) {
            if (!tree.hidden(path) && !temporarySave(path)) mark(path, "delete");
        } else if (!stamp.same(now->second))
            mark(path, "edit");
    }
    if (initialized) {
        for (auto& [path, stamp] : tree.files) {
            if (stop.stop_requested()) return fail(cancelled);
            if (!base.files.contains(path)) mark(path, "add");
        }
    }
    result.changes.reserve(pending.size());
    for (auto& [_, change] : pending)
        result.changes.push_back(std::move(change));
    return result;
}
} // namespace

Status LocalChanges::connected(const Snapshot& server) const {
    ScanLease lease(archive_.revisions(), stop_);
    if (!lease) return fail(cancelled);
    BaselineFile file(archive_.revisions(), stop_);
    if (server.provider != Provider::Perforce || !file.safe(root_)) return fail("Perforce local cache unavailable");
    Worktree tree;
    if (auto s = tree.scan(root_, nullptr, stop_); !s) return s;
    if (stop_.stop_requested()) return fail(cancelled);
    if (auto s = file.save(server, tree.files); !s) return s;
    return archive_.store(server);
}

void LocalChanges::initialize() const {
    // An existing baseline is compared when the panel opens. Do not walk a
    // large project just to throw away that same comparison on every launch.
    std::error_code ec;
    if (archive_.revisions().empty() || fs::exists(archive_.revisions() / baselineName, ec) || ec) return;
    (void)refresh();
}

Result<Snapshot> LocalChanges::refresh() const {
    ScanLease lease(archive_.revisions(), stop_);
    if (!lease) return fail(cancelled);
    BaselineFile file(archive_.revisions(), stop_);
    if (!file.safe(root_)) return fail("Perforce local cache unavailable");
    Baseline base;
    auto exists = file.read(base);
    if (!exists) return fail(exists.error());
    Worktree tree;
    if (auto s = tree.scan(root_, *exists ? &base.files : nullptr, stop_); !s) return fail(s.error());
    if (stop_.stop_requested()) return fail(cancelled);
    if (!*exists) {
        base.server = archive_.snapshot().value_or(Snapshot{Provider::Perforce, "Local"});
        // Older pending archives recorded the changelist but no staged flags.
        for (auto& change : base.server.changes) {
            change.staged = !change.changelist.empty();
            change.unstaged = !change.staged;
        }
        if (auto s = file.save(base.server, tree.files); !s) return fail(s.error());
    }
    return compare(base, tree, *exists, stop_);
}
} // namespace Editor::Vcs
