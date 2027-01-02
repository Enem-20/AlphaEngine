#include "Repository.hpp"
#include "OfflineEdits.hpp"
#include "PendingFiles.hpp"
#include "PerforceSync.hpp"
#include "SwarmDelivery.hpp"
#include "RepositoryCommands.hpp"
#include "ProjectHistory.hpp"
#include <Alpha/Contracts/IO.hpp>
#include <map>
#include <set>

namespace Editor::Vcs {
namespace {
using Alpha::Engine::fail;
using namespace cli;
struct Git {
    const Commands& cli;
    Result<Snapshot> status() const {
        auto prefix = cli.git({"rev-parse", "--show-prefix"});
        auto output = cli.git({"status", "--porcelain=v1", "--untracked-files=all", "-z", "--", "."});
        if (!prefix || !output) return fail(output ? prefix.error() : output.error());
        strip(*prefix);
        Snapshot result{Provider::Git};
        auto branch = cli.git({"symbolic-ref", "--short", "HEAD"});
        if (!branch) branch = cli.git({"rev-parse", "--short", "HEAD"});
        if (!branch) return fail(branch.error());
        result.branch = *branch;
        strip(result.branch);
        auto names = cli.git({"for-each-ref", "--format=%(refname:short)", "refs/heads", "refs/remotes"});
        if (!names) return fail(names.error());
        std::string_view refs = *names;
        while (!refs.empty()) {
            auto ref = next(refs, '\n');
            strip(ref);
            if (!ref.empty()) result.branches.push_back(std::move(ref));
        }
        std::string_view lines = *output;
        while (!lines.empty()) {
            auto line = next(lines);
            if (line.size() < 4 || line[2] != ' ') return fail("Invalid git status record");
            auto path = line.substr(3), xy = line.substr(0, 2);
            std::string from;
            if (xy.find_first_of("RC") != xy.npos) from = next(lines);
            if (!path.starts_with(*prefix)) continue;
            path.erase(0, prefix->size());
            if (from.starts_with(*prefix))
                from.erase(0, prefix->size());
            else
                from.clear();
            if (!safe(cli.root, path)) continue;
            result.changes.push_back(
                {std::move(path), xy, std::move(from), xy[0] != ' ' && xy[0] != '?', xy[1] != ' '});
        }
        return result;
    }
    Result<std::vector<Revision>> history(const std::string& file, std::string* lookup = nullptr,
                                          const std::string& id = {}) const {
        auto output = cli.git({"log", "--follow", "--relative", "-100", "--name-status", "-z",
                               "--format=%H%x00%an%x00%aI%x00%s", "--", file});
        if (!output) return fail(output.error());
        std::vector<Revision> rows;
        std::string_view text = *output;
        while (!text.empty()) {
            Revision rev{next(text), next(text), next(text), next(text)};
            auto action = next(text);
            while (action.starts_with('\n') || action.starts_with('\r'))
                action.erase(0, 1);
            if (action.empty() || text.empty()) return fail("Invalid git history response");
            auto path = next(text);
            if (action[0] == 'R' || action[0] == 'C') path = next(text);
            if (lookup && id == rev.id && safe(cli.root, path)) *lookup = path;
            rows.emplace_back(std::move(rev));
        }
        return rows;
    }
    Result<std::string> read(const std::string& path, const std::string& revision) const {
        bool index = revision == "index";
        auto ref = revision == "head" ? "HEAD" : revision;
        if (ref.empty() || ref.starts_with('-') || ref.contains('\0') || ref.contains(':') || ref.size() > 512)
            return fail("Invalid Git revision");
        std::string id;
        if (!index) {
            auto hash = cli.git({"rev-parse", "--verify", "--end-of-options", ref + "^{commit}"});
            if (hash) {
                id = *hash;
                strip(id);
            } else if (ref != "HEAD" || cli.stop.stop_requested())
                return fail(hash.error());
        }
        auto blob = [&](const std::string& file) { return cli.git({"cat-file", "blob", id + ":./" + file}); };
        if (index || !id.empty()) {
            auto data = blob(path);
            if (data || cli.stop.stop_requested()) return data;
            if (!index) {
                std::string before;
                if (history(path, &before, id) && !before.empty() && before != path) return blob(before);
            }
        }
        auto snapshot = status();
        if (snapshot)
            for (auto& change : snapshot->changes)
                if (change.path == path) {
                    if (!change.from.empty() && !index && ref == "HEAD") return blob(change.from);
                    if ((index && (change.status.front() == 'D' || change.status == "??")) ||
                        (ref == "HEAD" && (change.status.front() == 'A' || change.status == "??")))
                        return std::string{};
                }
        return fail("File unavailable in Git revision");
    }
    Status apply(Action action, const std::string& path) const {
        if (action != Action::Stage && action != Action::Unstage) return fail("Choose a Git action");
        auto snapshot = status();
        if (!snapshot) return fail(snapshot.error());
        auto it = std::ranges::find(snapshot->changes, path, &Change::path);
        if (it == snapshot->changes.end()) return fail("File has no Git changes");
        Args command;
        if (action == Action::Stage)
            command = {"add", "--", path};
        else {
            if (!it->staged) return fail("File has no staged changes");
            if (cli.git({"rev-parse", "--verify", "HEAD"}))
                command = {"restore", "--staged", "--", path};
            else
                command = {"rm", "--cached", "--", path};
            if (!it->from.empty() && it->status[0] == 'R' && safe(cli.root, it->from)) command.push_back(it->from);
        }
        auto done = cli.git(command);
        if (!done) return fail(done.error());
        return {};
    }
};

struct Perforce {
    const Commands& cli;
    static constexpr const char* fileFields =
        "depotFile,clientFile,action,actionOwner,change,workRev,haveRev,headRev,type,headType,ourLock,otherLock,otherOpen";
    static bool synced(const Alpha::Json::Value& row) {
        const auto have = field(row, "haveRev");
        return !have.empty() && have == field(row, "headRev");
    }
    static std::string openedIn(const Alpha::Json::Value& row) {
        auto id = field(row, "change");
        if (id.empty() && !field(row, "action").empty()) return "default";
        return id;
    }
    static bool exclusive(std::string_view type) {
        const auto modifiers = type.find('+');
        return modifiers != type.npos && type.find('l', modifiers) != type.npos;
    }
    static bool exclusiveEdit(const Alpha::Json::Value& row) {
        return exclusive(field(row, "headType")) || exclusive(field(row, "type"));
    }
    static bool lockedElsewhere(const Alpha::Json::Value& row) {
        return row.find("otherLock") || (row.find("otherOpen") && exclusiveEdit(row));
    }
    static std::string identity(const Alpha::Json::Value& info) {
        return field(info, "serverID") + "/" + field(info, "serverAddress") + "/" +
               field(info, "clientName") + "/";
    }
    Status remember(const fs::path& file, const Alpha::Json::Value& record, bool opened) const {
        // fstat action is local to this client. A reconcile -n action is only
        // a proposal and must never grant access to an exclusive file.
        if (opened) return OfflineEdits::exclusive(cli.root, file, false);
        auto type = field(record, "type");
        if (type.empty()) type = field(record, "headType");
        if (type.empty()) return {};
        return OfflineEdits::exclusive(cli.root, file, exclusive(type));
    }
    static std::string diskStamp(const fs::path& path, std::string_view action) {
        std::error_code ec;
        if (!fs::exists(path, ec)) return !ec && action.ends_with("delete") ? "missing" : "";
        if (ec || action.ends_with("delete") || !fs::is_regular_file(path, ec) || ec) return {};
        auto size = fs::file_size(path, ec);
        if (ec) return {};
        auto time = fs::last_write_time(path, ec);
        if (ec) return {};
        return std::to_string(size) + "/" + std::to_string(time.time_since_epoch().count());
    }
    static std::string stamp(const fs::path& path, const Alpha::Json::Value& row, std::string* disk = nullptr) {
        auto state = diskStamp(path, field(row, "action"));
        if (disk) *disk = state;
        if (state.empty()) return {};
        return field(row, "depotFile") + "#" + field(row, "workRev") + "/" + state;
    }
    static std::string openStamp(const fs::path& path, const Alpha::Json::Value& row, std::string* disk = nullptr) {
        auto result = stamp(path, row, disk);
        if (!result.empty())
            result += "/" + field(row, "type") + "/" + field(row, "haveRev") + "/" + field(row, "actionOwner");
        return result;
    }
    Status verifyWorkspace() const { return cli.verifyWorkspace(); }
    Result<Snapshot> status() const {
        auto info = cli.p4({"info"});
        if (!info) return fail(info.error());
        Snapshot result{Provider::Perforce};
        if (!info->empty()) result.branch = field(info->front(), "clientName");
        if (result.branch.empty() || result.branch == "*unknown*") return fail("Configure P4CLIENT for this project");
        const auto workspace = identity(info->front());
        auto pending = cli.p4({"changes", "-s", "pending", "-c", result.branch, "-m", "100"}, true);
        if (!pending) return fail(pending.error());
        result.branches.emplace_back("CL default");
        for (auto& row : *pending) {
            auto desc = field(row, "desc");
            auto newline = desc.find_first_of("\r\n");
            if (newline != desc.npos) desc.resize(newline);
            result.branches.emplace_back("CL " + field(row, "change") + "  " + desc);
        }
        auto scope = escape(cli.root) + "/...";
        auto list = [&](Args args, bool opened) -> Status {
            auto records = cli.p4(args, true);
            if (!records) return fail(records.error());
            for (auto& row : *records) {
                auto file = pathFromUtf8(field(row, "clientFile"));
                if (file.empty()) continue;
                auto path = utf8(file.lexically_relative(cli.root));
                if (!safe(cli.root, path) || path.contains("...")) continue;
                // Local connection settings and credentials must not become
                // automatic suggestions. Explicitly opened files stay visible.
                if (!opened && field(row, "action") == "add" && !path.contains('/') && localSettings(file.filename()))
                    continue;
                if (auto s = remember(file, row, opened && !field(row, "action").empty()); !s) return s;
                auto version = opened ? openStamp(file, row) : stamp(file, row);
                if (opened && !version.empty()) version.insert(0, workspace);
                result.changes.push_back({path,
                                          field(row, "action"),
                                          {},
                                          opened,
                                          !opened,
                                          opened ? openedIn(row) : std::string{},
                                          std::move(version),
                                          false,
                                          opened && row.find("ourLock"),
                                          exclusive(field(row, "type"))});
            }
            return {};
        };
        if (auto s = list({"fstat", "-Ro", "-T", fileFields, scope}, true); !s)
            return fail(s.error());
        if (auto s = list({"reconcile", "-n", scope}, false); !s) return fail(s.error());
        return result;
    }
    Result<std::vector<Revision>> history(const std::string& file) const {
        std::vector<Revision> rows;
        auto log = cli.p4({"filelog", "-m", "100", escape(cli.root / pathFromUtf8(file))}, true);
        if (!log) return fail(log.error());
        for (auto& entry : *log)
            for (unsigned i = 0; i < 100; ++i) {
                auto key = std::to_string(i), rev = field(entry, "rev" + key);
                if (rev.empty()) break;
                auto desc = "CL " + field(entry, "change" + key) + "  " + field(entry, "desc" + key);
                strip(desc);
                rows.push_back(
                    {"#" + rev, field(entry, "user" + key), date(field(entry, "time" + key)), std::move(desc)});
            }
        return rows;
    }
    Result<std::string> read(const std::string& file, const std::string& revision) const {
        auto name = escape(cli.root / pathFromUtf8(file));
        auto rev = revision;
        if (!rev.starts_with('#') && !rev.starts_with('@')) rev = "#" + rev;
        if (rev != "#have" && rev != "#head" &&
            (rev.size() < 2 || rev.size() > 12 || rev.find_first_not_of("0123456789", 1) != rev.npos))
            return fail("Invalid Perforce revision");
        auto stat = cli.p4({"fstat", "-T", "headAction,action,headRev,haveRev,clientFile,headType,type", name}, true);
        if (!stat) return fail(stat.error());
        if (stat->empty()) {
            std::error_code ec;
            if ((rev == "#have" || rev == "#head") && fs::is_regular_file(cli.root / pathFromUtf8(file), ec) && !ec)
                return std::string{};
            return fail("Perforce file is unavailable");
        }
        auto& f = stat->front();
        if (auto s = remember(pathFromUtf8(file), f, !field(f, "action").empty()); !s) return fail(s.error());
        if (rev == "#have" && field(f, "haveRev").empty()) {
            if (field(f, "action") == "add" || field(f, "action") == "move/add") return std::string{};
            return fail("No synced revision. Choose head");
        }
        if (rev == "#head" && (field(f, "headAction").ends_with("delete") || field(f, "headRev").empty()))
            return std::string{};
        auto which = cli.p4({"fstat", "-T", "headRev,headAction", name + rev}, true);
        if (!which) return fail(which.error());
        if (which->empty()) return fail("Perforce revision is unavailable");
        if (field(which->front(), "headAction").ends_with("delete")) return std::string{};
        return cli.run("p4", {"-d", utf8(cli.root)}, {"print", "-q", name + rev});
    }
    Status reconcile(const std::string& file, std::string_view expected, std::string_view seen) const {
        auto path = cli.root / pathFromUtf8(file);
        auto name = escape(path);
        if (expected != "add" && expected != "edit" && expected != "delete")
            return fail("Select one pending add, edit or delete");
        auto preview = cli.p4({"reconcile", "-n", name}, true);
        if (!preview) return fail(preview.error());
        auto notice = [](const auto& row) { return row.find("level") && !row.find("action"); };
        std::erase_if(*preview, notice);
        if (preview->size() != 1) return fail("File no longer pending. Refresh and review its changelist");
        const auto& row = preview->front();
        auto current = stamp(path, row);
        if (field(row, "action") != expected || pathFromUtf8(field(row, "clientFile")) != path || current.empty() ||
            (!seen.empty() && current != seen) || !safe(cli.root, file))
            return fail("Workspace changed. Refresh and confirm again");
        // Restrict the second command to this one path and the previewed
        // operation. Never let a newly restored file turn into an edit or add.
        auto flag = expected == "delete" ? "-d" : expected == "edit" ? "-e" : "-a";
        auto done = cli.p4({"reconcile", flag, name});
        if (!done) return fail(done.error() + ". Refresh to check the pending changelist before retrying");
        std::erase_if(*done, notice);
        if (done->size() != 1 || field(done->front(), "action") != expected ||
            field(done->front(), "depotFile") != field(row, "depotFile"))
            return fail("Unexpected reconcile response. Refresh before retrying");
        return remember(path, done->front(), true);
    }
    Status apply(Action action, const std::string& file, std::string_view expected, std::string_view seen) const {
        if (action == Action::Reconcile) return reconcile(file, expected, seen);
        if (action != Action::Add) return fail("Choose a Perforce action");
        auto path = cli.root / pathFromUtf8(file);
        std::error_code ec;
        if (!fs::is_regular_file(path, ec) || ec) return fail("Expected a local file");
        auto name = escape(path);
        auto state = cli.p4({"fstat", "-T", "action,haveRev,headAction,clientFile", name}, true);
        if (!state) return fail(state.error());
        if (state->size() > 1) return fail("Ambiguous Perforce mapping");
        if (!state->empty() && !field(state->front(), "action").empty())
            return fail("File already open. Refresh changes");
        if (!state->empty() && !field(state->front(), "headAction").ends_with("delete"))
            return fail("File already in Perforce");
        // Only open the specified file. Do not fetch, sync or revert local bytes.
        Args args = name == utf8(path) ? Args{"add", name} : Args{"add", "-f", utf8(path)};
        auto done = cli.p4(args);
        if (!done) return fail(done.error() + ". Refresh before retrying to check whether the file was opened");
        if (done->empty() || field(done->front(), "action").empty()) return fail("Perforce did not open this file");
        return remember(path, done->front(), true);
    }
};

// Save-time probes never enumerate the entire workspace. The caller owns
// caching and applies any exclusive guards only if the binding is still current.
struct SaveFiles {
    const Commands& cli;
    std::string user, client;
    AccessReason failure{AccessReason::None};
    Status bind() {
        auto info = cli.p4({"info"});
        if (!info) return fail(info.error());
        failure = AccessReason::Mapping;
        if (info->size() != 1) return fail("Unknown Perforce workspace");
        const auto& row = info->front();
        user = field(row, "userName");
        client = field(row, "clientName");
        auto base = field(row, "clientRoot");
        if (client.empty() || client == "*unknown*" || user.empty() || base.empty() || utf8(cli.root).contains("...") ||
            (!cli.settings->client.empty() && cli.settings->client != client) ||
            (!cli.settings->user.empty() && cli.settings->user != user))
            return fail("Check the Perforce workspace and user before saving");
        if (base != "null") {
            auto workspace = projectDirectory(pathFromUtf8(base));
            if (!workspace || !within(*workspace, cli.root)) return fail("Project outside the Perforce workspace");
        }
        cli.settings->client = client;
        cli.settings->user = user;
        failure = AccessReason::None;
        return {};
    }
    Status check(std::span<SaveCheckout> batch) const {
        struct File {
            SaveCheckout* result;
            std::string depot;
            bool seen{};
        };
        std::map<fs::path, File> files;
        Args args{"where"};
        for (auto& result : batch) {
            auto path = cli.root / pathFromUtf8(result.path);
            files.emplace(path, File{&result});
            args.push_back(escape(path));
        }
        auto mappings = cli.p4(args, true);
        if (!mappings) return fail(mappings.error());
        for (const auto& row : *mappings) {
            if (row.find("unmap")) continue;
            auto it = files.find(pathFromUtf8(field(row, "path")));
            if (it == files.end() || !it->second.depot.empty() ||
                !field(row, "clientFile").starts_with("//" + client + "/"))
                return fail("Ambiguous Perforce mapping");
            it->second.depot = field(row, "depotFile");
        }
        args = {"fstat", "-T", "clientFile,depotFile,action,actionOwner,type,headType,haveRev,headRev,headAction,"
                              "otherOpen,otherLock"};
        for (auto& [path, file] : files) {
            if (!file.depot.starts_with("//")) {
                file.result->message = "File outside the Perforce workspace view";
                file.result->reason = AccessReason::Mapping;
            } else
                args.push_back(escape(path));
        }
        if (args.size() == 3) return {};
        // A silent or truncated success is not evidence of an untracked file.
        // Each literal filespec must yield either a record or a missing warning.
        std::size_t missing{};
        auto state = cli.p4(args, true, &missing);
        if (!state) return fail(state.error());
        if (state->size() + missing != args.size() - 3) return fail("Incomplete Perforce file status");
        for (const auto& row : *state) {
            auto local = pathFromUtf8(field(row, "clientFile"));
            auto it = files.find(local);
            if (it == files.end() || it->second.seen || it->second.depot != field(row, "depotFile"))
                return fail("Perforce mapping changed. Refresh workspace");
            it->second.seen = true;
            auto& out = *it->second.result;
            auto action = field(row, "action");
            auto have = field(row, "haveRev");
            out.exclusive = Perforce::exclusiveEdit(row);
            std::error_code ec;
            const bool synced = Perforce::synced(row);
            if (Perforce::lockedElsewhere(row)) {
                out.message = "File locked by another Perforce workspace";
                out.reason = AccessReason::Locked;
            } else if (!action.empty()) {
                if (field(row, "actionOwner") != user ||
                    (action != "edit" && action != "add" && action != "move/add")) {
                    out.message = "Review the existing Perforce open before saving";
                    out.reason = AccessReason::Pending;
                } else if (action == "edit" && !synced) {
                    out.message = "Review this edit against the current Perforce revision";
                    out.reason = AccessReason::Outdated;
                } else {
                    out.state = SaveState::Open;
                    out.added = action != "edit";
                }
            } else if (field(row, "headAction").ends_with("delete") && have.empty())
                out.state = SaveState::Untracked;
            else if (!synced || !fs::is_regular_file(local, ec) || ec) {
                out.message = "File not synced to the current Perforce revision";
                out.reason = AccessReason::Outdated;
            } else {
                out.message = "Save starts a background checkout for this file.";
                out.reason = AccessReason::Checkout;
            }
        }
        for (const auto& [path, file] : files) {
            auto& out = *file.result;
            if (!file.seen && out.message.empty()) out.state = SaveState::Untracked;
        }
        return {};
    }
};

// A batch always contains literal paths chosen by the user.
// Verify every path before starting any write, then check the server's report
// and the resulting open state. A partial command is never replayed.
struct FileUpdate {
    const Commands& cli;
    std::string user, workspace;
    bool lock{};
    using Batch = pending::Batch;

    static Status response(const Batch& batch, const Records& rows, bool reverting) {
        std::map<std::string_view, const Change*> expected;
        for (const auto& [path, item] : batch.items) expected.emplace(item.depot, item.selected);
        for (const auto& row : rows) {
            if (row.find("level") && !row.find("depotFile")) continue;
            auto it = expected.find(field(row, "depotFile"));
            if (it == expected.end() || (reverting && field(row, "oldAction") != it->second->status))
                return fail("Unexpected file in Perforce response");
            expected.erase(it);
        }
        if (!expected.empty()) return fail("Perforce did not confirm " + expected.begin()->second->path);
        return {};
    }
    static bool restore(const Args& command) { return command.front() == "revert" && command[1] != "-k"; }
    Status prepare(const Args& command, Batch& batch) const {
        const auto& op = command.front();
        Args preview;
        if (op == "reconcile") {
            preview = command;
            preview.insert(preview.begin() + 1, "-n");
        } else {
            preview = {"fstat", "-T", Perforce::fileFields};
            if (op != "edit") preview.push_back("-Ro");
        }
        auto records = cli.p4(batch.arguments(preview), true);
        if (!records) return fail(records.error());
        std::set<std::string> depots;
        for (const auto& row : *records) {
            if (row.find("level") && !row.find("depotFile")) continue;
            auto local = pathFromUtf8(field(row, "clientFile"));
            auto path = utf8(local.lexically_relative(cli.root));
            auto it = batch.items.find(path);
            auto depot = field(row, "depotFile");
            if (it == batch.items.end() || !depot.starts_with("//") || !depots.insert(depot).second ||
                !it->second.depot.empty() || !safe(cli.root, path))
                return fail("Ambiguous Perforce mapping");
            auto& item = it->second;
            const auto& file = *item.selected;
            const auto action = field(row, "action");
            item.depot = std::move(depot);
            item.exclusive = Perforce::exclusive(field(row, "headType"));
            if ((lock || op == "edit") && Perforce::lockedElsewhere(row))
                return fail("File locked by another Perforce workspace. Check " + path);
            if ((op == "edit" || (lock && action == "edit")) && !Perforce::synced(row))
                return fail("Checkout requires the current synced revision. Check " + path);
            if (op == "edit") {
                std::error_code ec;
                if (!action.empty() || !fs::is_regular_file(local, ec) || ec)
                    return fail("Checkout requires a synced, unopened file. Check " + path);
                continue;
            }
            if (file.staged && (Perforce::openedIn(row) != file.changelist || field(row, "actionOwner") != user ||
                                bool(row.find("ourLock")) != file.locked))
                return fail("Perforce open or owner changed. Refresh " + path);
            if (op == "reconcile" && action == "add" && !path.contains('/') && localSettings(local.filename()))
                return fail("Do not add local Perforce credentials");
            auto current = file.staged ? Perforce::openStamp(local, row, &item.disk) : Perforce::stamp(local, row);
            if (file.staged && !current.empty()) current.insert(0, workspace);
            if (action != file.status || (!file.stamp.empty() && file.stamp != current) ||
                (current.empty() && (op != "revert" || restore(command))) ||
                (restore(command) && field(row, "haveRev").empty()))
                return fail("Workspace changed. Refresh and review " + path);
        }
        for (const auto& [path, item] : batch.items)
            if (item.depot.empty()) return fail("File unavailable or changed. Refresh " + path);
        if (op == "revert") {
            auto args = command;
            args.insert(args.begin() + 1, "-n");
            auto preview = cli.p4(batch.arguments(args));
            if (!preview) return fail(preview.error());
            return response(batch, *preview, true);
        }
        return {};
    }
    Status execute(const Args& command, Batch& batch) const {
        const auto& op = command.front();
        const bool reverting = op == "revert";
        if (restore(command)) {
            // A backup and confirmation refer to a specific local file state.
            // Refresh that state just before a destructive operation.
            for (auto& [path, item] : batch.items) item.depot.clear();
            if (auto s = prepare(command, batch); !s) return s;
        }
        for (const auto& [path, item] : batch.items) {
            if (!safe(cli.root, path)) return fail("Project path changed. Check " + path);
            if (restore(command) && Perforce::diskStamp(cli.root / pathFromUtf8(path), item.selected->status) != item.disk)
                return fail("Local contents changed before revert. Refresh " + path);
            // Preserve the +l guard even if a successful revert loses its reply.
            if (reverting && item.exclusive)
                if (auto s = OfflineEdits::exclusive(cli.root, pathFromUtf8(path), true); !s) return s;
        }
        auto result = cli.p4(batch.arguments(command));
        if (!result) return fail(result.error());
        if (auto s = response(batch, *result, reverting); !s) return s;
        if (lock && op != "lock") {
            // An unsubmitted change to +l does not yet prevent other edits.
            // Protect submit immediately as well, without changing other opens.
            Args locks{"lock"};
            for (const auto& [path, item] : batch.items)
                if (!item.selected->locked) locks.push_back(escape(cli.root / pathFromUtf8(path)));
            if (locks.size() > 1) {
                auto locked = cli.p4(locks);
                if (!locked) return fail("Opened for edit. Lock not confirmed. " + locked.error());
            }
        }
        auto state = cli.p4(batch.arguments({"fstat", "-Ro", "-T", Perforce::fileFields}), true);
        if (!state) return fail(state.error());
        if (reverting) {
            if (!state->empty()) return fail("Files still open after revert");
            return {};
        }
        if (auto s = response(batch, *state, false); !s) return s;
        for (const auto& row : *state) {
            auto file = pathFromUtf8(field(row, "clientFile"));
            auto path = utf8(file.lexically_relative(cli.root));
            auto it = batch.items.find(path);
            if (it == batch.items.end() || field(row, "depotFile") != it->second.depot)
                return fail("Perforce mapping changed");
            const auto& old = *it->second.selected;
            // Another client can submit between preflight and edit. Do not
            // promote a local draft onto a stale or newly locked revision.
            if ((op == "edit" || lock) && field(row, "action") == "edit" &&
                (!Perforce::synced(row) || Perforce::lockedElsewhere(row)))
                return fail("Revision or lock changed during checkout. Review " + path);
            const auto& id = op == "edit" ? std::string("default") : command[1] == "-t" ? old.changelist : command.back();
            if (Perforce::openedIn(row) != id || field(row, "actionOwner") != user ||
                field(row, "action") != (op == "edit" ? "edit" : old.status) ||
                (lock && !row.find("ourLock")) || (op == "unlock" && row.find("ourLock")) ||
                (command.back() == "+l" && !Perforce::exclusive(field(row, "type"))))
                return fail("Unexpected Perforce state for " + path);
            if (auto s = OfflineEdits::exclusive(cli.root, file, false); !s) return s;
        }
        return {};
    }
};

struct Pending {
    Commands cli;
    Result<Changelist> update(pending::Operation operation, std::span<const Change> files) const {
        auto plan = pending::Plan::make(cli.root, operation, files);
        if (!plan) return fail(plan.error());
        if (auto s = cli.verifyWorkspace(); !s) return fail(s.error());
        auto info = cli.p4({"info"});
        if (!info) return fail(info.error());
        if (info->size() != 1 || field(info->front(), "userName").empty()) return fail("Unknown Perforce user");
        auto mode = std::get_if<Checkout>(&operation);
        const bool lock = mode && (*mode == Checkout::LockSubmit || *mode == Checkout::ExclusiveType);
        FileUpdate update{cli, field(info->front(), "userName"), Perforce::identity(info->front()), lock};
        auto destination = std::get_if<const Changelist*>(&operation);
        auto target = destination ? *destination : nullptr;
        for (const auto& id : plan->sources) {
            auto source = cli.p4({"describe", "-s", id});
            if (!source) return fail(source.error());
            if (source->size() != 1 || field(source->front(), "change") != id ||
                field(source->front(), "status") != "pending" ||
                field(source->front(), "user") != update.user ||
                field(source->front(), "client") != field(info->front(), "clientName"))
                return fail("Source CL " + id + " must be pending and yours in this workspace");
            // reopen -c moves live opens only. It neither transfers the shelf
            // nor changes any of its revisions, even when no opens remain.
            if (source->front().find("shelved") && !target)
                return fail("Move open files from CL " + id + " to default first. Its shelf will stay intact.");
        }
        for (auto& [command, batches] : plan->groups)
            for (auto& batch : batches)
                if (auto s = update.prepare(command, batch); !s) return fail(s.error());
        const bool numbered = target && target->id != "default";
        if (numbered) {
            auto before = inspect(target->id);
            if (!before) return fail(before.error());
            if (*before != *target) return fail("Target changelist changed. Review it before moving files");
        }
        for (auto& [command, batches] : plan->groups)
            for (auto& batch : batches)
                if (auto s = update.execute(command, batch); !s)
                    return fail(s.error() + ". Some files may have changed. Refresh before continuing");
        if (!numbered) return target ? *target : Changelist{};
        auto result = inspect(target->id);
        if (!result) return fail(result.error() + ". Refresh to check the target changelist");
        if (result->submitted || result->shelved || result->id != target->id || result->owner != target->owner ||
            result->client != target->client || result->server != target->server ||
            result->description != target->description || !plan->matches(*result))
            return fail("Unexpected changelist contents. Refresh and review before continuing");
        return result;
    }
    struct Open {
        std::string path, action, stamp;
    };
    Result<std::map<std::string, Open>> opened(const std::string& id) const {
        Args args{"fstat", "-Ro", "-T", Perforce::fileFields};
        if (id != "default") args.insert(args.end(), {"-e", id});
        args.push_back(escape(cli.root) + "/...");
        auto files = cli.p4(args, true);
        if (!files) return fail(files.error());
        std::map<std::string, Open> result;
        for (const auto& row : *files) {
            if (Perforce::openedIn(row) != id) continue;
            auto file = pathFromUtf8(field(row, "clientFile"));
            auto path = utf8(file.lexically_relative(cli.root));
            auto depot = field(row, "depotFile");
            if (!safe(cli.root, path) || path.contains("...") || !depot.starts_with("//") ||
                depot.find_first_of("\r\n\t") != depot.npos)
                return fail("Unsafe Perforce mapping");
            auto stamp = Perforce::openStamp(file, row);
            if (!result.emplace(depot, Open{path, field(row, "action"), stamp}).second)
                return fail("Ambiguous Perforce mapping");
        }
        return result;
    }
    Result<Changelist> inspect(const std::string& id, std::vector<fs::path>* exclusiveFiles = nullptr) const {
        if (id.empty() || id.size() > 10 || id.front() == '0' || id.find_first_not_of("0123456789") != id.npos)
            return fail("Choose a numbered Perforce changelist");
        auto info = cli.p4({"info"});
        if (!info) return fail(info.error());
        // -O also resolves an original pending number after a submit renumber.
        auto state = cli.p4({"describe", "-s", "-O", id});
        if (!state) return fail(state.error());
        if (info->size() != 1 || state->size() != 1) return fail("Unknown Perforce changelist");
        const auto& meta = state->front();
        const auto& where = info->front();
        Changelist cl;
        cl.id = field(meta, "change");
        cl.owner = field(meta, "user");
        cl.server = field(where, "serverID") + "/" + field(where, "serverAddress");
        cl.client = field(meta, "client");
        cl.description = field(meta, "desc");
        strip(cl.description);
        cl.submitted = field(meta, "status") == "submitted";
        cl.restricted = field(meta, "changeType") == "restricted";
        if (cl.owner.empty() || cl.owner != field(where, "userName") || cl.client.empty() ||
            cl.client != field(where, "clientName"))
            return fail("Changelist belongs to a different user or workspace");
        if (cl.submitted) {
            Args files{"where"};
            // Limit each argv batch for Windows, even for large submissions.
            std::size_t length{};
            for (unsigned i = 0;; ++i) {
                auto depot = field(meta, "depotFile" + std::to_string(i));
                if (!depot.empty()) {
                    if (!depot.starts_with("//")) return fail("Invalid depot path");
                    length += depot.size() + 4;
                    files.push_back(depot);
                    if (length < 16384) continue;
                }
                if (files.size() == 1) break;
                auto mappings = cli.p4(files);
                if (!mappings) return fail(mappings.error());
                for (const auto& row : *mappings) {
                    auto path = utf8(pathFromUtf8(field(row, "path")).lexically_relative(cli.root));
                    if (!safe(cli.root, path)) return fail("Submitted files outside this project");
                    cl.paths.push_back(path);
                }
                if (depot.empty()) break;
                files.resize(1);
                length = 0;
            }
            if (auto s = perforce::SwarmDelivery(cli).inspectReview(cl); !s) return fail(s.error());
            return cl;
        }
        if (cl.id != id || field(meta, "status") != "pending") return fail("Unknown Perforce change status");
        cl.stamp = utf8(cli.root) + "\n" + field(where, "serverAddress") + "\n" + field(meta, "time");
        if (meta.find("shelved")) {
            cl.shelved = true;
            auto shelf = cli.p4({"describe", "-s", "-S", id});
            if (!shelf) return fail(shelf.error());
            if (shelf->size() != 1 || field(shelf->front(), "change") != id)
                return fail("Cannot identify shelf");
            const auto& contents = shelf->front();
            for (unsigned i = 0;; ++i) {
                auto suffix = std::to_string(i), depot = field(contents, "depotFile" + suffix);
                if (depot.empty()) break;
                if (!depot.starts_with("//") || depot.find_first_of("\r\n\t") != depot.npos)
                    return fail("Invalid shelved depot path");
                cl.shelf.push_back({std::move(depot), field(contents, "action" + suffix),
                                    field(contents, "rev" + suffix), field(contents, "digest" + suffix)});
            }
            if (cl.shelf.empty()) return fail("Cannot identify shelf");
        }
        auto files = opened(id);
        if (!files) return fail(files.error());
        for (unsigned i = 0;; ++i) {
            auto key = std::to_string(i), depot = field(meta, "depotFile" + key);
            if (depot.empty()) break;
            auto iter = files->find(depot);
            if (iter == files->end()) return fail("Changelist contains files outside this project");
            const auto& file = iter->second;
            if (file.action != field(meta, "action" + key) || file.stamp.empty())
                return fail("Check changed or missing workspace files");
            cl.paths.push_back(file.path);
            cl.actions.push_back(file.action);
            if (exclusiveFiles && Perforce::exclusive(field(meta, "type" + key)))
                exclusiveFiles->push_back(pathFromUtf8(file.path));
            cl.stamp += "\n" + file.action + ":" + file.stamp;
            // Check contents only on an explicit review or confirmation. Normal
            // status refresh and offline browsing never hash entire workspaces.
            if (!cl.shelved && !file.action.ends_with("delete")) {
                if (cli.stop.stop_requested()) return fail("Version control cancelled");
                auto fingerprint = AssetFingerprint::read(cli.root / pathFromUtf8(file.path));
                if (!fingerprint) return fail(fingerprint.error());
                cl.stamp += "/" + fingerprint->digest;
            }
            files->erase(iter);
        }
        if (!files->empty()) return fail("Changelist changed. Check again");
        if (auto s = perforce::SwarmDelivery(cli).inspectReview(cl); !s) return fail(s.error());
        return cl;
    }
    Result<Changelist> create(const std::string& description, std::span<const std::string> paths) const {
        if (paths.empty() || description.size() > 16384 || description.contains('\0') ||
            description.find_first_not_of(" \t\r\n") == description.npos)
            return fail("Select open files and enter a description");
        std::set<std::string_view> selected(paths.begin(), paths.end());
        if (selected.size() != paths.size()) return fail("Duplicate file in selection");
        for (const auto& path : paths)
            if (!safe(cli.root, path) || path.contains("...")) return fail("Unsafe project file");
        auto files = opened("default");
        if (!files) return fail(files.error());
        std::string form = "Change:\tnew\n\nDescription:\n\t";
        for (char c : description) {
            if (c == '\r') continue;
            form += c;
            if (c == '\n') form += '\t';
        }
        form += "\n\nFiles:\n";
        std::size_t added{};
        for (const auto& [depot, file] : *files)
            if (!file.stamp.empty() && selected.contains(file.path)) {
                form += "\t" + depot + "\n";
                ++added;
            }
        if (added != selected.size()) return fail("Choose files already open in the default changelist");
        auto done = cli.run("p4", {"-d", utf8(cli.root)}, {"change", "-i"}, false, form);
        if (!done) return fail(done.error() + ". Refresh pending changes before retrying");
        if (!done->starts_with("Change ")) return fail("Check pending changes before retrying");
        auto cl = inspect(done->substr(7, done->find(' ', 7) - 7));
        if (!cl) return fail(cl.error() + ". Refresh pending changes");
        if (cl->paths.size() != paths.size() ||
            !std::ranges::all_of(cl->paths, [&](auto& path) { return selected.contains(path); }))
            return fail("Changelist files changed. Refresh pending changes");
        return cl;
    }
    Result<Changelist> publish(Publish action, const Changelist& expected) const {
        // The review workflow re-reads the snapshot immediately before
        // each write, after preparing the form or verifying the shelf.
        if (action == Publish::Review)
            return perforce::SwarmDelivery(cli).request(expected, [&](const auto& id) { return inspect(id); });
        std::vector<fs::path> exclusiveFiles;
        auto current = inspect(expected.id, action == Publish::Submit ? &exclusiveFiles : nullptr);
        if (!current) return fail(current.error());
        if (current->submitted || *current != expected)
            return fail("Changelist or workspace changed. Check and confirm again");
        if (current->paths.empty()) return fail("Select a changelist with open files");
        if (current->shelved) return fail("Existing shelf preserved. Prepare a separate changelist for these files.");
        if (action != Publish::Submit && action != Publish::Shelve) return fail("Unknown change operation");
        // A successful submit closes checkouts, even if its reply never reaches
        // us. Preserve the guard first. A later fstat clears it for files still open.
        for (const auto& file : exclusiveFiles)
            if (auto s = OfflineEdits::exclusive(cli.root, file, true); !s) return fail(s.error());
        auto sent = cli.p4(action == Publish::Submit ? Args{"submit", "-K", "-c", expected.id}
                                                     : Args{"shelve", "-c", expected.id});
        if (!sent) return fail(sent.error() + ". Check changelist status before retrying");
        auto result = inspect(expected.id);
        if (!result) return fail(result.error() + ". Check changelist status before retrying");
        if (action == Publish::Submit ? !result->submitted : !result->shelved)
            return fail("Unknown result. Check changelist status before retrying");
        return result;
    }
};

bool deleted(const Snapshot& state, const std::string& path) {
    return std::ranges::any_of(state.changes, [&](const auto& row) {
        return row.path == path &&
               (state.provider == Provider::Git ? row.status.contains('D') : row.status.ends_with("delete"));
    });
}
} // namespace

Result<Provider> Repository::resolve() {
    if (cancel_.stop_requested()) return fail("Version control cancelled");
    auto root = projectDirectory(root_);
    if (!root) return fail(root.error());
    root_ = std::move(*root);
    if (provider_ == Provider::Auto) {
        Commands cli{root_, cancel_};
        auto git = cli.git({"rev-parse", "--is-inside-work-tree"});
        if (cancel_.stop_requested()) return fail("Version control cancelled");
        provider_ = git && git->starts_with("true") ? Provider::Git : Provider::Perforce;
    }
    return provider_;
}
Status Repository::verifyWorkspace() const {
    if (cancel_.stop_requested()) return fail("Version control cancelled");
    if (provider_ == Provider::Git) return fail("Select Perforce");
    auto root = projectDirectory(root_);
    if (!root) return fail(root.error());
    Commands cli{*root, cancel_};
    return Perforce{cli}.verifyWorkspace();
}
Result<SyncPlan> Repository::previewSync() {
    auto provider = resolve();
    if (!provider) return fail(provider.error());
    if (*provider != Provider::Perforce) return fail("Select Perforce");
    return perforce::GetLatest{{root_, cancel_}}.preview();
}
Status Repository::sync(const SyncPlan& expected) {
    auto provider = resolve();
    if (!provider) return fail(provider.error());
    if (*provider != Provider::Perforce) return fail("Select Perforce");
    return perforce::GetLatest{{root_, cancel_}}.apply(expected);
}
Result<Changelist> Repository::inspect(const std::string& id) {
    auto provider = resolve();
    if (!provider) return fail(provider.error());
    if (*provider != Provider::Perforce) return fail("Select Perforce");
    return Pending{{root_, cancel_}}.inspect(id);
}
Result<Changelist> Repository::create(const std::string& description, std::span<const std::string> paths) {
    auto provider = resolve();
    if (!provider) return fail(provider.error());
    if (*provider != Provider::Perforce) return fail("Select Perforce");
    return Pending{{root_, cancel_}}.create(description, paths);
}
Result<Changelist> Repository::moveTo(const Changelist& target, std::span<const Change> files) {
    auto provider = resolve();
    if (!provider) return fail(provider.error());
    if (*provider != Provider::Perforce) return fail("Select Perforce");
    return Pending{{root_, cancel_}}.update(&target, files);
}
Status Repository::unopen(std::span<const Change> files) {
    auto provider = resolve();
    if (!provider) return fail(provider.error());
    if (*provider != Provider::Perforce) return fail("Select Perforce");
    auto result = Pending{{root_, cancel_}}.update(pending::Cancel::Keep, files);
    if (!result) return fail(result.error());
    return {};
}
Status Repository::checkout(std::span<const Change> files, Checkout mode) {
    auto provider = resolve();
    if (!provider) return fail(provider.error());
    if (*provider != Provider::Perforce) return fail("Select Perforce");
    auto result = Pending{{root_, cancel_}}.update(mode, files);
    if (!result) return fail(result.error());
    return {};
}
Result<std::vector<SaveCheckout>> Repository::editAccess(std::span<const std::string> paths) {
    auto provider = resolve();
    if (!provider) return fail(provider.error());
    if (*provider != Provider::Perforce) return fail("Select Perforce");
    std::vector<SaveCheckout> result;
    if (paths.empty()) return result;
    std::set<std::string_view> seen;
    std::vector<std::size_t> batches;
    std::size_t bytes{};
    for (const auto& path : paths) {
        if (!safe(root_, path) || path.contains("...") || path.find_first_of("\r\n\t") != path.npos ||
            !seen.insert(path).second)
            return fail("Unsafe or duplicate edit path");
        auto length = escape(root_ / pathFromUtf8(path)).size() + 4;
        if (length > pending::Batch::limit) return fail("Perforce file path too long");
        if (bytes + length > pending::Batch::limit) {
            batches.push_back(result.size());
            bytes = 0;
        }
        bytes += length;
        result.push_back({path});
    }
    batches.push_back(result.size());
    Commands cli{root_, cancel_};
    SaveFiles files{cli};
    auto status = files.bind();
    std::size_t start{};
    for (auto end : batches) {
        if (!status) break;
        status = files.check(std::span(result).subspan(start, end - start));
        if (status) start = end;
    }
    if (cancel_.stop_requested()) return fail("Version control cancelled");
    if (!status) {
        const auto& message = status.error();
        const bool offline = message.starts_with("Perforce offline.") || message.contains("timed out");
        for (auto& item : std::span(result).subspan(start)) {
            if (!item.message.empty()) continue;
            item.state = offline ? SaveState::Offline : SaveState::Blocked;
            item.message = message;
            item.reason = files.failure;
        }
    }
    return result;
}
Status Repository::revert(std::span<const Change> files) {
    auto provider = resolve();
    if (!provider) return fail(provider.error());
    if (*provider != Provider::Perforce) return fail("Select Perforce");
    auto result = Pending{{root_, cancel_}}.update(pending::Cancel::Restore, files);
    if (!result) return fail(result.error());
    return {};
}
Result<std::vector<Change>> Repository::ignoredAdds(std::span<const Change> files) {
    auto provider = resolve();
    if (!provider) return fail(provider.error());
    if (*provider != Provider::Perforce) return fail("Select Perforce");
    Commands cli{root_, cancel_};
    std::vector<Change> result;
    Args args{"ignores", "-i"};
    std::map<fs::path, const Change*> candidates;
    std::size_t bytes{};
    auto flush = [&]() -> Status {
        if (candidates.empty()) return {};
        // "ignores -i" is a local command. Even with -Mj its output is plain
        // text. Match whole absolute paths from this batch, including spaces.
        auto output = cli.run("p4", {"-d", utf8(root_)}, args);
        if (!output) return fail(output.error());
        std::string_view lines = *output;
        while (!lines.empty()) {
            auto line = next(lines, '\n');
            strip(line);
            if (line.empty()) continue;
            constexpr std::string_view suffix = " ignored";
            if (!line.ends_with(suffix)) return fail("Unexpected p4 ignores response");
            line.resize(line.size() - suffix.size());
            auto item = candidates.find(pathFromUtf8(line));
            if (item == candidates.end()) return fail("Unknown path from p4 ignores");
            result.push_back(*item->second);
            result.back().ignored = true;
            candidates.erase(item);
        }
        candidates.clear();
        args.resize(2);
        bytes = 0;
        return {};
    };
    for (const auto& file : files) {
        if (!file.staged || file.status != "add") continue;
        if (!safe(root_, file.path) || file.path.find_first_of("\r\n\t") != file.path.npos ||
            file.path.contains("..."))
            return fail("Unsafe path in Perforce add list");
        auto path = root_ / pathFromUtf8(file.path);
        auto name = utf8(path);
        auto size = name.size() + 4;
        if (size > pending::Batch::limit) return fail("Perforce file path too long");
        if (bytes + size > pending::Batch::limit)
            if (auto s = flush(); !s) return fail(s.error());
        if (!candidates.emplace(path, &file).second) return fail("Ambiguous add list");
        args.push_back(std::move(name));
        bytes += size;
    }
    if (auto s = flush(); !s) return fail(s.error());
    return result;
}
Result<Changelist> Repository::publish(Publish action, const Changelist& expected) {
    auto provider = resolve();
    if (!provider) return fail(provider.error());
    if (*provider != Provider::Perforce) return fail("Select Perforce");
    return Pending{{root_, cancel_}}.publish(action, expected);
}
Result<Snapshot> Repository::status() {
    auto backend = resolve();
    if (!backend) return fail(backend.error());
    Commands cli{root_, cancel_};
    return *backend == Provider::Git ? Git{cli}.status() : Perforce{cli}.status();
}
Result<std::vector<Revision>> Repository::history(const std::string& path) {
    auto backend = resolve();
    if (!backend) return fail(backend.error());
    if (!safe(root_, path) || (*backend == Provider::Perforce && path.contains("...")))
        return fail("Unsafe project file");
    Commands cli{root_, cancel_};
    return *backend == Provider::Git ? Git{cli}.history(path) : Perforce{cli}.history(path);
}
Result<ProjectPage> Repository::projectHistory(const std::string& cursor, std::size_t offset) {
    auto provider = resolve();
    if (!provider) return fail(provider.error());
    Commands commands{root_, cancel_};
    if (*provider == Provider::Git) return project::GitProject{commands}.history(cursor, offset);
    return project::PerforceProject{commands}.history(cursor);
}
Result<std::vector<Change>> Repository::changes(const std::string& a, const std::string& b) {
    auto provider = resolve();
    if (!provider) return fail(provider.error());
    Commands commands{root_, cancel_};
    if (*provider == Provider::Git) return project::GitProject{commands}.changes(a, b);
    return project::PerforceProject{commands}.changes(a, b);
}
Result<RevisionPair> Repository::compare(const Change& change, const std::string& a, const std::string& b) {
    auto provider = resolve();
    if (!provider) return fail(provider.error());
    Commands commands{root_, cancel_};
    const bool git = *provider == Provider::Git;
    if (git ? !project::gitId(a) || !project::gitId(b) : !project::changelist(a) || !project::changelist(b))
        return fail("Select two valid project revisions");
    return project::compare(change, a, b, [&](const std::string& path, const std::string& id) {
        return git ? project::GitProject{commands}.read(path, id) : project::PerforceProject{commands}.read(path, id);
    });
}
Result<std::string> Repository::read(const std::string& path, const std::string& revision) {
    auto backend = resolve();
    if (!backend) return fail(backend.error());
    if (!safe(root_, path) || (*backend == Provider::Perforce && path.contains("...")))
        return fail("Unsafe project file");
    if (revision == "work") {
        auto file = root_ / pathFromUtf8(path);
        std::error_code ec;
        if (!fs::exists(file, ec) && !ec) {
            auto snapshot = status();
            if (snapshot && deleted(*snapshot, path)) return std::string{};
            return fail("Local file not found");
        }
        if (!fs::is_regular_file(file, ec) || ec) return fail("Expected a local file");
        auto size = fs::file_size(file, ec);
        if (ec || size > maxBytes) return fail("Expected a file up to 64 MiB");
        std::string bytes(size, '\0');
        Alpha::IO::InputFile in(file, Alpha::IO::binary);
        if (!in.read(bytes.data(), size) || in.peek() != EOF) return fail("Cannot read local file");
        return bytes;
    }
    Commands cli{root_, cancel_};
    return *backend == Provider::Git ? Git{cli}.read(path, revision) : Perforce{cli}.read(path, revision);
}
Status Repository::apply(Action action, const std::string& path, std::string_view expected, std::string_view seen) {
    auto backend = resolve();
    if (!backend) return fail(backend.error());
    if (!safe(root_, path) || (*backend == Provider::Perforce && path.contains("...")))
        return fail("Unsafe project file");
    if (*backend == Provider::Perforce && action == Action::Edit) {
        const Change file{path};
        return checkout(std::span(&file, 1), Checkout::Edit);
    }
    Commands cli{root_, cancel_};
    return *backend == Provider::Git ? Git{cli}.apply(action, path) : Perforce{cli}.apply(action, path, expected, seen);
}
} // namespace Editor::Vcs
