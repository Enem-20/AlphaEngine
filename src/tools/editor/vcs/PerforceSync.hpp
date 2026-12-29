#pragma once
#include "ProjectHistory.hpp"
#include <algorithm>
#include <map>
#include <set>

namespace Editor::Vcs::perforce {
using Alpha::Engine::fail;
using cli::field;

class GetLatest {
    using Row = Alpha::Json::Value;
    const cli::Commands commands_;

    Status identify(SyncPlan& plan) const {
        Row info;
        if (auto s = commands_.verifyWorkspace(&info); !s) return s;
        plan.client = field(info, "clientName");
        const auto user = field(info, "userName");
        auto& config = *commands_.settings;
        if ((!config.client.empty() && config.client != plan.client) || user.empty() ||
            (!config.user.empty() && config.user != user))
            return fail("Check the Perforce workspace and user before syncing");
        config.client = plan.client;
        config.user = user;
        auto spec = commands_.p4({"client", "-o"});
        if (!spec) return fail(spec.error());
        if (spec->size() != 1 || field(spec->front(), "Client") != plan.client)
            return fail("Cannot identify the Perforce view");
        const auto& client = spec->front();
        plan.stream = field(client, "Stream");
        // An identical depot revision can mean a different destination after a
        // view change. Access timestamps change on reads, so omit those.
        plan.identity = cli::utf8(commands_.root) + "\n" + field(info, "serverID") + "\n" +
                        field(info, "serverAddress") + "\n" + config.port + "\n" + user;
        for (auto key : {"Root", "LineEnd", "Options", "StreamAtChange"})
            plan.identity += "\n" + field(client, key);
        for (auto prefix : {"View", "ChangeView", "AltRoots"})
            for (unsigned i = 0;; ++i) {
                const auto key = prefix + std::to_string(i);
                if (!client.find(key)) break;
                plan.identity += "\n" + key + "=" + cli::field(client, key);
            }
        return {};
    }

    std::string relative(const Row& row) const {
        auto file = pathFromUtf8(field(row, "clientFile"));
        return cli::utf8(file.lexically_relative(commands_.root));
    }
    static bool safeName(const std::string& name) {
        return !name.contains("...") && name.find_first_of("\r\n\t") == name.npos;
    }
    // -x takes one absolute path per line, avoiding platform argv limits.
    std::string argument(const std::string& name, const std::string& change = {}) const {
        auto path = cli::escape(commands_.root / pathFromUtf8(name));
        if (!change.empty()) path += "@" + change;
        return path + "\n";
    }
    Result<cli::Records> incoming(const std::string& scope, const std::string& change) const {
        // Ask for metadata only for incoming files on the usual path. Opened
        // files (and clobber warnings in allwrite workspaces) can appear only
        // as unstructured notices. Reconstruct these from fstat, never parse
        // translated CLI messages as a list of paths.
        const auto target = scope + "@" + change;
        auto preview = commands_.p4({"sync", "-n", target}, true);
        if (!preview || preview->empty()) return preview;
        cli::Args args{"fstat", "-T", "clientFile,depotFile,headAction,headType,headRev,haveRev,action"};
        std::string files;
        for (const auto& row : *preview) {
            if (row.find("level")) {
                args.push_back(target);
                return commands_.p4(args);
            }
            const auto name = relative(row);
            if (!cli::safeRelative(name) || !safeName(name)) return fail("Unsafe Perforce sync path");
            files += argument(name, change);
        }
        auto rows = commands_.p4Files(args, files);
        if (rows && rows->size() != preview->size()) return fail("Incoming file list changed. Preview again");
        return rows;
    }
    std::string conflict(const SyncFile& file, const Row& row) const {
        const auto name = pathFromUtf8(file.path);
        for (const auto& part : name)
            if (cli::localSettings(part)) return "Local Perforce settings are protected";
        if (field(row, "headType").starts_with("symlink") || !cli::safe(commands_.root, file.path))
            return "Unsafe path or symbolic link";
        if (!field(row, "action").empty()) return "Checked out here. Submit or revert first";
        std::error_code ec;
        const auto status = std::filesystem::symlink_status(commands_.root / name, ec);
        if (status.type() == std::filesystem::file_type::not_found)
            return file.have.empty() ? "" : "Missing locally. Restore or reconcile first";
        if (ec || !std::filesystem::is_regular_file(status)) return "Not a regular file";
        if (file.have.empty()) return "Local file exists. Move or back it up first";
        return {};
    }
    Status inspect(SyncPlan& plan, const cli::Records& records) const {
        std::map<std::string, std::size_t> check;
        std::set<std::string> paths;
        std::string files;
        for (const auto& row : records) {
            if (commands_.stop.stop_requested()) return fail("Version control cancelled");
            auto revision = field(row, "headRev"), have = field(row, "haveRev");
            auto action = field(row, "headAction");
            const bool deleted = action.ends_with("delete");
            if (revision.empty() && row.find("action") && have.empty()) continue; // Local add.
            if (action.empty() || !project::number(revision) || (!have.empty() && !project::number(have)))
                return fail("Invalid incoming Perforce revision");
            if (have == revision || (deleted && have.empty())) continue;
            auto path = relative(row), depot = field(row, "depotFile");
            if (!cli::safeRelative(path) || !safeName(path) || !depot.starts_with("//") || !paths.insert(path).second)
                return fail("Unsafe or ambiguous Perforce sync mapping");
            SyncFile file{path, deleted ? "delete" : have.empty() ? "add" : "update", revision, depot, {}, have};
            file.conflict = conflict(file, row);
            if (file.conflict.empty() && !have.empty()) {
                files += argument(path);
                if (!check.emplace(depot, plan.files.size()).second) return fail("Ambiguous Perforce sync mapping");
            }
            plan.files.push_back(std::move(file));
        }
        // diff -sl compares against #have, including read-only files that were
        // changed externally. Never run it for unrelated project files.
        if (check.empty()) return {};
        auto states = commands_.p4Files({"diff", "-sl"}, files);
        if (!states) return fail(states.error());
        for (const auto& row : *states) {
            auto entry = check.extract(field(row, "depotFile"));
            if (entry.empty()) return fail("Unexpected Perforce diff result");
            auto& file = plan.files[entry.mapped()];
            if (relative(row) != file.path || field(row, "rev") != file.have)
                return fail("Workspace changed while checking files. Preview again");
            if (field(row, "status") != "same") file.conflict = "Modified locally. Reconcile or back up first";
        }
        if (!check.empty()) return fail("Cannot verify all local files. Preview again");
        return {};
    }

  public:
    explicit GetLatest(cli::Commands commands) : commands_(std::move(commands)) {}
    Result<SyncPlan> preview() const {
        SyncPlan plan;
        if (!safeName(cli::utf8(commands_.root))) return fail("Unsafe Perforce project path");
        if (auto status = identify(plan); !status) return fail(status.error());
        const auto scope = cli::escape(commands_.root) + "/...";
        auto latest = commands_.p4({"changes", "-s", "submitted", "-m", "1", scope});
        if (!latest) return fail(latest.error());
        if (latest->empty()) return plan;
        plan.change = field(latest->front(), "change");
        if (latest->size() != 1 || !project::number(plan.change) || field(latest->front(), "status") != "submitted")
            return fail("Cannot determine the latest submitted changelist");
        auto records = incoming(scope, plan.change);
        if (!records) return fail(records.error());
        if (auto s = inspect(plan, *records); !s) return fail(s.error());
        std::ranges::sort(plan.files, {}, &SyncFile::path);
        return plan;
    }
    Status apply(const SyncPlan& expected) const {
        if (expected.blocked()) return fail("Resolve the listed conflicts before syncing");
        auto current = preview();
        if (!current) return fail(current.error());
        if (*current != expected) return fail("Workspace or incoming revisions changed. Preview again");
        if (expected.files.empty()) return {};
        std::map<std::string, const SyncFile*> pending;
        std::string files;
        for (const auto& file : expected.files) {
            if (!pending.emplace(file.depot, &file).second) return fail("Ambiguous Perforce sync mapping");
            files += argument(file.path, expected.change);
        }
        // Scope every write to the approved paths and submitted snapshot.
        // Safe sync checks local contents again just before overwriting.
        auto rows = commands_.p4Files({"sync", "-s"}, files);
        if (!rows) return fail(rows.error() + ". Sync may be partial. Preview again");
        for (const auto& row : *rows) {
            auto entry = pending.extract(field(row, "depotFile"));
            if (entry.empty()) return fail("Unexpected sync response. Check local files and preview again");
            const auto& file = *entry.mapped();
            const auto action = field(row, "action");
            // Perforce reports the removed have revision for a deletion.
            const auto& revision = file.action == "delete" ? file.have : file.revision;
            const auto verb = file.action == "add" ? "added" : file.action == "delete" ? "deleted" : "updated";
            if (relative(row) != file.path || field(row, "rev") != revision || action != verb)
                return fail("Unexpected sync result for " + file.path + ". Preview again");
        }
        if (!pending.empty()) return fail("Sync incomplete. Preview again");
        // The CLI can report incoming files before they reach disk. Confirm
        // that the reviewed snapshot no longer has outstanding transfers.
        auto remaining = commands_.p4({"sync", "-n", cli::escape(commands_.root) + "/...@" + expected.change}, true);
        if (!remaining) return fail(remaining.error() + ". Cannot confirm sync. Preview again");
        if (!remaining->empty()) return fail("Sync incomplete. Preview again");
        return {};
    }
};
} // namespace Editor::Vcs::perforce
