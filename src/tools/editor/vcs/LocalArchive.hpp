#pragma once
#include "AssetFingerprint.hpp"
#include "Repository.hpp"
#include "SwarmReview.hpp"
#include "PerforceConfig.hpp"
#include <Alpha/Contracts/IO.hpp>
#include <Alpha/Engine/SaveFile.hpp>
#include <algorithm>
#include <cstdlib>

namespace Editor::Vcs {
// Read-only with respect to the workspace. Only a successful server read
// publishes a revision. Connection failures can never turn into empty blobs.
class LocalArchive {
    using Path = std::filesystem::path;
    Path directory_, revisions_;
    static Path cache() {
        auto env = [](const char* name) {
            const char* p = std::getenv(name);
            return p ? Path(p) : Path{};
        };
        auto directory = env("LOCALAPPDATA");
        if (directory.empty()) directory = env("XDG_CACHE_HOME");
        if (directory.empty()) {
            directory = env("HOME");
            if (!directory.empty()) directory /= ".cache";
        }
        return directory;
    }
    static std::string id(std::string_view key) { return AssetFingerprint::hash(key); }
    static constexpr std::uintmax_t limit = 64ull * 1024 * 1024;
    Result<std::string> read(const std::string& key) const {
        using namespace Alpha::Engine;
        if (revisions_.empty()) return fail("User cache unavailable");
        const auto file = revisions_ / (id(key) + ".snapshot");
        std::error_code ec;
        if (std::filesystem::is_symlink(file, ec) || std::filesystem::file_size(file, ec) > limit + 32 || ec)
            return fail("This revision has not been downloaded yet.");
        auto value = readDocumentFile(file);
        if (!value || value->size() < 32 || value->compare(0, 16, id(key)) ||
            value->compare(16, 16, id(std::string_view(*value).substr(32))))
            return fail("Cached revision is incomplete. Waiting for the server.");
        value->erase(0, 32);
        return value;
    }
    Status publish(const std::string& key, std::string_view bytes) const {
        using namespace Alpha::Engine;
        if (revisions_.empty() || bytes.size() > limit) return fail("Revision cache unavailable or file too large");
        std::error_code ec;
        std::filesystem::create_directories(revisions_, ec);
        if (ec || std::filesystem::is_symlink(revisions_, ec) || ec) return fail("Cannot create revision cache");
        std::filesystem::permissions(revisions_, std::filesystem::perms::owner_all,
                                     std::filesystem::perm_options::replace, ec);
        if (ec) return fail("Cannot restrict revision cache permissions");
        const auto file = revisions_ / (id(key) + ".snapshot");
        if (std::filesystem::is_symlink(file, ec)) return fail("Unsafe revision cache entry");
        ec.clear();
        // Bounded cache. Explicit recovery copies live outside this directory.
        constexpr std::uintmax_t budget = 256ull * 1024 * 1024;
        std::uintmax_t used = bytes.size() + 32;
        struct Entry {
            Path file;
            std::filesystem::file_time_type stamp;
            std::uintmax_t size;
        };
        std::vector<Entry> entries;
        using Iterator = std::filesystem::directory_iterator;
        for (Iterator it(revisions_, ec); !ec && it != Iterator{}; it.increment(ec)) {
            auto p = it->path();
            if (p == file || p.extension() != ".snapshot" || p.stem().string().size() != 16 || it->is_symlink(ec) ||
                !it->is_regular_file(ec))
                continue;
            auto size = it->file_size(ec);
            if (ec) break;
            used += size;
            entries.push_back({p, it->last_write_time(ec), size});
        }
        if (ec) return fail("Cannot inspect revision cache");
        std::string value = id(key) + id(bytes);
        value += bytes;
        if (auto s = writeDocumentFile(file, value); !s) return s;
        if (used > budget || entries.size() >= 512) {
            std::ranges::sort(entries, {}, &Entry::stamp);
            for (size_t i = 0; i < entries.size() && (used > budget || entries.size() - i >= 512); ++i)
                if (std::filesystem::remove(entries[i].file, ec)) used -= entries[i].size;
        }
        return {};
    }
    static std::string key(const std::string& file, const std::string& revision) {
        return "file/" + revision + "/" + file;
    }

  public:
    // Unshelved drafts are user data. Cleaning the revision cache must not
    // remove the only copy of an edit.
    static Path draftHome() {
        if (auto p = std::getenv("LOCALAPPDATA"); p && Path(p).is_absolute()) return Path(p);
        if (auto p = std::getenv("XDG_DATA_HOME"); p && Path(p).is_absolute()) return Path(p);
        if (auto p = std::getenv("HOME"); p && Path(p).is_absolute()) return Path(p) / ".local/share";
        return {};
    }
    // Pending deliveries and local originals belong to the on-disk project.
    // Server snapshots, history and worktree baselines belong to one connection.
    const Path& folder() const { return directory_; }
    const Path& revisions() const { return revisions_; }
    static std::string connection(const Path& root) {
        auto settings = ProjectConfig::read(root, true);
        if (!settings) return {};
        auto value = [](const std::string& configured, const char* variable) {
            const char* env = std::getenv(variable);
            return configured.empty() && env ? std::string(env) : configured;
        };
        auto& p = settings->config;
        return value(p.port, "P4PORT") + "\n" + value(p.client, "P4CLIENT") + "\n" + value(p.user, "P4USER");
    }
    explicit LocalArchive(const Path& root, Path base = cache()) {
        if (!base.is_absolute() || root.empty()) return;
        const auto name = root.generic_u8string();
        directory_ = base / "AlphaEngine" / "perforce" / id(std::string(name.begin(), name.end()));
        auto key = connection(root);
        if (key.empty()) return;
        revisions_ = key == "\n\n" ? directory_ : directory_ / ("workspace-" + id(key));
    }
    static std::string identity(const Changelist& list) {
        auto files = list.paths;
        std::ranges::sort(files);
        std::string state = list.server + "\n" + list.owner + "\n" + list.client + "\n" + list.description;
        for (const auto& file : files)
            state += "\n" + file;
        return id(state);
    }
    static std::string reviewIdentity(const Changelist& list, bool copy) {
        auto source = copy ? SwarmReview::source(list.description) : std::string_view{};
        auto state = list.server + "\n" + list.owner + "\n" + list.client + "\n";
        state += source.empty() ? std::string_view(list.id) : source;
        state += list.restricted ? "\nrestricted" : "\npublic";
        // Swarm rewrites the description asynchronously. A copy has the
        // same depot entries as the original but no workspace opens.
        if (copy) {
            for (const auto& file : list.shelf)
                state += "\n" + file.depot + "\t" + file.action + "\t" + file.revision + "\t" + file.digest;
        } else {
            auto files = list.paths;
            std::ranges::sort(files);
            for (const auto& file : files) state += "\n" + file;
        }
        return id(state);
    }
    bool matchesDelivery(const Changelist& list) const {
        auto text = Alpha::Engine::readDocumentFile(directory_ / "delivery");
        if (!text) return false;
        const bool copy = text->contains(" review-copy ");
        if (copy || text->contains(" review "))
            return !list.submitted && text->ends_with(reviewIdentity(list, copy));
        if (!text->ends_with(identity(list))) return false;
        return (!list.submitted || text->contains(" submit ")) && (!list.shelved || text->contains(" shelve "));
    }
    bool deliveryConfirmed(const Changelist& list) const {
        auto text = Alpha::Engine::readDocumentFile(directory_ / "delivery");
        if (!text) return false;
        if (text->contains(" review-copy ") || text->contains(" review "))
            return list.shelved && (!list.reviewChange.empty() || SwarmReview::requested(list.description) ||
                                    !SwarmReview::id(list.description).empty());
        return list.submitted || list.shelved;
    }
    Status recordDelivery(std::string_view id, const Changelist* list = nullptr,
                          Publish action = Publish::Submit) const {
        using namespace Alpha::Engine;
        if (directory_.empty()) return fail("No local delivery journal");
        auto marker = directory_ / "delivery";
        if (id.empty()) return writeDocumentFile(marker, "");
        std::error_code ec;
        if (!std::filesystem::is_directory(directory_, ec) || ec) return fail("Refresh before publishing");
        if (!delivery().empty()) return fail("Verify the previous submission first");
        std::string data(id);
        if (list && action == Publish::Review)
            data += (list->shelved ? " review-copy " : " review ") + reviewIdentity(*list, list->shelved);
        else if (list) data += (action == Publish::Submit ? " submit " : " shelve ") + identity(*list);
        return writeDocumentFile(marker, data);
    }
    std::string delivery() const {
        if (directory_.empty()) return {};
        std::error_code ec;
        auto marker = directory_ / "delivery";
        if (std::filesystem::file_size(marker, ec) > 80 || ec) return {};
        auto value = Alpha::Engine::readDocumentFile(marker);
        if (!value) return {};
        auto key = value->substr(0, value->find(' '));
        return key.find_first_not_of("0123456789") == std::string::npos ? key : std::string{};
    }
    Status store(const std::string& file, const std::string& revision, std::string_view data) const {
        return publish(key(file, revision), data);
    }
    Result<std::string> load(const std::string& file, const std::string& revision) const {
        return read(key(file, revision));
    }
    // A sync moves the Have/Head aliases. Numbered revisions remain valid.
    Status forgetAliases(const std::string& file) const {
        if (revisions_.empty()) return {};
        std::error_code ec;
        if (std::filesystem::is_symlink(revisions_, ec)) return Alpha::Engine::fail("Unsafe revision cache");
        for (const auto* rev : {"have", "head"}) {
            std::filesystem::remove(revisions_ / (id(key(file, rev)) + ".snapshot"), ec);
            if (ec) return Alpha::Engine::fail("Could not invalidate cached revision for " + file);
        }
        return {};
    }
    Status store(const Snapshot& info) const {
        Alpha::IO::Writer out;
        out << Alpha::IO::quoted(info.branch) << '\n';
        for (const auto& c : info.changes)
            out << Alpha::IO::quoted(c.path) << ' ' << Alpha::IO::quoted(c.status) << ' '
                << Alpha::IO::quoted(c.from) << ' ' << Alpha::IO::quoted(c.changelist) << '\n';
        return publish("pending", out.view());
    }
    Result<Snapshot> snapshot() const {
        auto data = read("pending");
        if (!data) return Alpha::Engine::fail(data.error());
        Alpha::IO::Reader in(*data);
        Snapshot result{Provider::Perforce};
        in >> Alpha::IO::quoted(result.branch);
        Change c;
        while (in >> Alpha::IO::quoted(c.path) >> Alpha::IO::quoted(c.status) >>
               Alpha::IO::quoted(c.from) >> Alpha::IO::quoted(c.changelist))
            result.changes.push_back(c);
        return result;
    }
    Status store(const std::string& path, const std::vector<Revision>& history) const {
        Alpha::IO::Writer out;
        for (auto& r : history)
            out << Alpha::IO::quoted(r.id) << ' ' << Alpha::IO::quoted(r.author) << ' '
                << Alpha::IO::quoted(r.date) << ' ' << Alpha::IO::quoted(r.message) << '\n';
        return publish("history/" + path, out.view());
    }
    std::vector<Revision> history(const std::string& path) const {
        std::vector<Revision> result;
        auto data = read("history/" + path);
        if (!data) return result;
        Alpha::IO::Reader in(*data);
        Revision r;
        while (in >> Alpha::IO::quoted(r.id) >> Alpha::IO::quoted(r.author) >>
               Alpha::IO::quoted(r.date) >> Alpha::IO::quoted(r.message))
            result.push_back(r);
        return result;
    }
};
} // namespace Editor::Vcs
