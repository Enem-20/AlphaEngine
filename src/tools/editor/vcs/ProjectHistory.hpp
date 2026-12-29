#pragma once
#include "RepositoryCommands.hpp"
#include <map>

namespace Editor::Vcs::project {
using Alpha::Engine::fail;
using cli::field;
using cli::next;
using cli::safeRelative;

inline bool gitId(std::string_view id) {
    return (id.size() == 40 || id.size() == 64) && id.find_first_not_of("0123456789abcdefABCDEF") == id.npos;
}
inline unsigned number(std::string_view id) {
    if (id.empty() || id.front() == '0') return 0;
    unsigned value{};
    const auto* end = id.data() + id.size();
    auto [last, ec] = std::from_chars(id.data(), end, value);
    return ec == std::errc{} && last == end ? value : 0;
}
inline unsigned changelist(std::string_view id) {
    return id.starts_with('@') ? number(id.substr(1)) : 0;
}
inline bool valid(const Change& change) {
    const bool rename = change.status == "R";
    return safeRelative(change.path) &&
           (rename ? safeRelative(change.from) && change.path != change.from : change.from.empty()) &&
           (rename || change.status == "A" || change.status == "D" || change.status == "T" || change.status == "M");
}
inline Change difference(std::string path, std::string status, std::string from = {}) {
    Change result;
    result.path = std::move(path);
    result.status = std::move(status);
    result.from = std::move(from);
    return result;
}

struct GitProject {
    const cli::Commands& commands;
    Result<ProjectPage> history(const std::string& tip, std::size_t offset) const {
        if ((!tip.empty() && !gitId(tip)) || (offset && tip.empty())) return fail("Invalid project history cursor");
        // Keep the starting SHA across pages even if HEAD has since advanced.
        auto data =
            commands.git({"log", "-z", "--no-show-signature", "--no-notes",
                          "--max-count=" + std::to_string(ProjectPage::limit + 1), "--skip=" + std::to_string(offset),
                          "--format=%H%x00%an%x00%aI%x00%s", tip.empty() ? "HEAD" : tip, "--", "."});
        if (!data) {
            if (tip.empty()) {
                auto refs = commands.git({"rev-list", "--all", "--max-count=1"});
                if (refs && refs->empty()) return ProjectPage{};
            }
            return fail(data.error());
        }
        ProjectPage page;
        std::string_view input = *data;
        while (!input.empty()) {
            if (page.history.size() == ProjectPage::limit) {
                page.hasMore = true;
                break;
            }
            Revision item{next(input), next(input), next(input), next(input)};
            if (!gitId(item.id) || item.date.empty()) return fail("Invalid Git history response");
            page.history.push_back(std::move(item));
        }
        return page;
    }

    Result<std::vector<Change>> changes(const std::string& a, const std::string& b) const {
        if (!gitId(a) || !gitId(b)) return fail("Select two Git commits");
        if (a == b) return std::vector<Change>{};
        auto data = commands.git({"diff", "--name-status", "--no-ext-diff", "--no-textconv", "--ignore-submodules=none",
                                  "--relative", "--find-renames", "-z", a, b, "--", "."});
        if (!data) return fail(data.error());
        std::vector<Change> changes;
        std::string_view input = *data;
        while (!input.empty()) {
            const auto status = next(input);
            if (status.empty()) return fail("Invalid Git difference record");
            std::string from;
            if (status.front() == 'R') from = next(input);
            auto item = difference(next(input), status.substr(0, 1), std::move(from));
            if (!valid(item)) return fail("Unsafe or unsupported Git difference");
            changes.push_back(std::move(item));
        }
        return changes;
    }

    Result<std::string> read(const std::string& path, const std::string& id) const {
        if (!gitId(id)) return fail("Invalid Git commit");
        // The path is already resolved for this side. Never consult HEAD,
        // local status or a later rename chain as a fallback.
        auto blob = commands.git({"cat-file", "blob", id + ":./" + path});
        if (blob || commands.stop.stop_requested()) return blob;
        auto entry = commands.git({"ls-tree", "-z", id, "--", path});
        if (entry && entry->starts_with("160000 commit ")) {
            auto linked = entry->substr(14, entry->find('\t') - 14);
            if (gitId(linked)) return "Subproject commit " + linked + "\n";
        }
        return fail(blob.error());
    }
};

struct DepotFile {
    std::string path, action, revision, digest, type;
    bool present() const { return !action.empty() && !action.ends_with("delete") && action != "purge"; }
};
struct Move {
    unsigned change;
    std::string from, to;
};
using Depot = std::map<std::string, DepotFile>;

// Diff the endpoints, not the union of all changed files. An add followed by
// a delete vanishes, and a sequence of moves follows the same source object.
inline std::vector<Change> endpoints(const Depot& old, const Depot& now, std::vector<Move> moves, bool reverse) {
    std::map<std::string, std::string> removed, added;
    std::vector<Change> result;
    for (const auto& [depot, file] : now) {
        const auto left = old.find(depot);
        if (left == old.end() || !left->second.present()) {
            if (file.present()) added.emplace(depot, file.path);
        } else if (!file.present())
            removed.emplace(depot, left->second.path);
        else {
            const auto& before = left->second;
            if (before.type != file.type)
                result.push_back(difference(file.path, "T"));
            else if (before.digest.empty() ? before.revision != file.revision : before.digest != file.digest)
                result.push_back(difference(file.path, "M"));
        }
    }
    std::ranges::sort(moves, {}, &Move::change);
    std::map<std::string, std::string> origins;
    for (const auto& [key, path] : removed)
        origins.emplace(key, key);
    for (const auto& move : moves) {
        auto origin = origins.extract(move.from);
        if (!origin.empty()) {
            origin.key() = move.to;
            origins.insert(std::move(origin));
        }
    }
    for (const auto& [dest, source] : origins) {
        auto it = added.find(dest);
        if (it == added.end()) continue;
        const auto& src = removed.find(source)->second;
        result.push_back(reverse ? difference(src, "R", it->second) : difference(it->second, "R", src));
        removed.erase(source);
        added.erase(it);
    }
    for (auto& [key, path] : removed)
        result.push_back(difference(std::move(path), reverse ? "A" : "D"));
    for (auto& [key, path] : added)
        result.push_back(difference(std::move(path), reverse ? "D" : "A"));
    std::ranges::sort(result, {}, &Change::path);
    return result;
}

struct PerforceProject {
    const cli::Commands& commands;
    std::string scope() const { return cli::escape(commands.root) + "/..."; }

    Result<ProjectPage> history(const std::string& cursor) const {
        if (cli::utf8(commands.root).contains("...")) return fail("Unsupported Perforce project path");
        if (!cursor.empty() && !changelist(cursor)) return fail("Invalid project changelist cursor");
        if (cursor == "@1") return ProjectPage{};
        auto path = scope();
        if (!cursor.empty()) path += "@" + std::to_string(changelist(cursor) - 1);
        auto rows =
            commands.p4({"changes", "-s", "submitted", "-L", "-m", std::to_string(ProjectPage::limit + 1), path}, true);
        if (!rows) return fail(rows.error());
        ProjectPage page;
        for (const auto& row : *rows) {
            if (page.history.size() == ProjectPage::limit) {
                page.hasMore = true;
                break;
            }
            auto id = field(row, "change");
            if (!number(id) || field(row, "status") != "submitted") return fail("Invalid Perforce history response");
            auto text = field(row, "desc");
            const auto end = text.find_first_of("\r\n");
            if (end != text.npos) text.resize(end);
            page.history.push_back({"@" + id, field(row, "user"), cli::date(field(row, "time")), std::move(text)});
        }
        return page;
    }
    // Ask for depot identities as well as client paths. Workspace views
    // may map the project to unrelated directories in several depots.
    Status collect(const cli::Args& args, Depot& out) const {
        auto rows = commands.p4(args, true);
        if (!rows) return fail(rows.error());
        for (const auto& row : *rows) {
            auto depot = field(row, "depotFile");
            auto local = pathFromUtf8(field(row, "clientFile"));
            if (!cli::within(commands.root, local)) return fail("Perforce history outside project");
            auto suffix = local.begin();
            for (auto ignored = commands.root.begin(); ignored != commands.root.end(); ++ignored)
                ++suffix;
            std::filesystem::path relative;
            for (; suffix != local.end(); ++suffix)
                relative /= *suffix;
            const auto path = cli::utf8(relative);
            if (!depot.starts_with("//") || !safeRelative(path) || path.contains("..."))
                return fail("Unsafe Perforce history mapping");
            DepotFile file{path, field(row, "headAction"), field(row, "headRev"), field(row, "digest"),
                           field(row, "headType")};
            if (file.action.empty() || !number(file.revision)) return fail("Invalid Perforce file revision");
            if (!out.emplace(std::move(depot), std::move(file)).second)
                return fail("Ambiguous Perforce history mapping");
        }
        return {};
    }
    Result<std::vector<Move>> integrations(unsigned first, unsigned last) const {
        auto rows = commands.p4({"integrated", "-s", std::to_string(first), scope()}, true);
        if (!rows) return fail(rows.error());
        std::vector<Move> result;
        for (const auto& row : *rows) {
            if (field(row, "how") != "moved from") continue;
            const auto change = number(field(row, "change"));
            if (change >= first && change <= last)
                result.push_back({change, field(row, "fromFile"), field(row, "toFile")});
        }
        return result;
    }
    Result<std::vector<Change>> changes(const std::string& a, const std::string& b) const {
        const unsigned left = changelist(a), right = changelist(b);
        if (cli::utf8(commands.root).contains("...")) return fail("Unsupported Perforce project path");
        if (!left || !right) return fail("Select two submitted Perforce changelists");
        if (left == right) return std::vector<Change>{};
        const auto low = std::min(left, right), high = std::max(left, right);
        const cli::Args fstat{"fstat", "-Ol", "-T", "depotFile,clientFile,headRev,headAction,headType,digest"};
        auto range = fstat;
        range.push_back(scope() + "@" + std::to_string(low + 1) + ",@" + std::to_string(high));
        Depot before, after;
        if (auto s = collect(range, after); !s) return fail(s.error());

        // Fetch the earlier endpoint only for paths actually touched. Bound
        // argv bytes as well as record count for Windows process creation.
        auto batch = fstat;
        std::size_t bytes{};
        bool moved = false;
        auto flush = [&]() -> Status {
            if (batch.size() == fstat.size()) return {};
            auto s = collect(batch, before);
            batch.resize(fstat.size());
            bytes = 0;
            return s;
        };
        for (const auto& [depot, file] : after) {
            moved |= file.action == "move/delete";
            if (file.revision == "1") continue;
            auto name = cli::escape(commands.root / pathFromUtf8(file.path)) + "@" + std::to_string(low);
            if (bytes + name.size() > 12000 || batch.size() >= 128)
                if (auto s = flush(); !s) return fail(s.error());
            bytes += name.size() + 3;
            batch.push_back(std::move(name));
        }
        if (auto s = flush(); !s) return fail(s.error());
        std::vector<Move> moves;
        if (moved) {
            auto result = integrations(low + 1, high);
            if (!result) return fail(result.error());
            moves = std::move(*result);
        }
        return endpoints(before, after, std::move(moves), left > right);
    }
    Result<std::string> read(const std::string& path, const std::string& id) const {
        if (!changelist(id) || path.contains("...") || cli::utf8(commands.root).contains("..."))
            return fail("Invalid Perforce history reference");
        auto name = cli::escape(commands.root / pathFromUtf8(path)) + id;
        auto rows = commands.p4({"fstat", "-T", "headRev,headAction", name}, true);
        if (!rows) return fail(rows.error());
        if (rows->size() != 1 || !number(field(rows->front(), "headRev")) ||
            field(rows->front(), "headAction").ends_with("delete"))
            return fail("Perforce revision unavailable");
        return commands.run("p4", {"-d", cli::utf8(commands.root)}, {"print", "-q", name});
    }
};

inline Result<RevisionPair> compare(const Change& c, const std::string& a, const std::string& b, auto&& read) {
    if (!valid(c)) return fail("Invalid project comparison path or action");
    RevisionPair pair;
    if (c.status != "A") {
        auto before = read(c.status == "R" ? c.from : c.path, a);
        if (!before) return fail(before.error());
        pair.first = std::move(*before);
    }
    if (c.status != "D") {
        auto after = read(c.path, b);
        if (!after) return fail(after.error());
        pair.second = std::move(*after);
    }
    return pair;
}
} // namespace Editor::Vcs::project
