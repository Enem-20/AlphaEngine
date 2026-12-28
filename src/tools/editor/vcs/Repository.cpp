#include "Repository.hpp"
#include "OfflineEdits.hpp"
#include "../core/ToolProcess.hpp"
#include <Alpha/Json/Json.hpp>
#include <charconv>
#include <ctime>
#include <fstream>
#include <map>
#include <set>

namespace Editor::Vcs {
namespace {
using Alpha::Engine::fail;
namespace fs = std::filesystem;
using Args = std::vector<std::string>;
using Records = std::vector<Alpha::Json::Value>;
constexpr std::size_t maxBytes = 64 * 1024 * 1024, maxMetadata = 16 * 1024 * 1024;
std::string utf8(const fs::path& path) {
    const auto s = path.generic_u8string();
    return {reinterpret_cast<const char*>(s.data()), s.size()};
}
std::string next(std::string_view& text, char delim = '\0') {
    auto end = text.find(delim);
    auto part = text.substr(0, end);
    text = end == text.npos ? std::string_view{} : text.substr(end + 1);
    return std::string(part);
}
void strip(std::string& text) {
    while (!text.empty() && (text.back() == '\n' || text.back() == '\r'))
        text.pop_back();
}
Result<fs::path> projectDirectory(const fs::path& path) {
    std::error_code ec;
    auto root = fs::canonical(path, ec);
    if (ec || !fs::is_directory(root, ec) || ec) return fail("Invalid project root");
    return root;
}
// A 'where' path may end in a wildcard or refer to a directory not synced yet.
// Compare components without resolving that suffix on disk.
bool within(const fs::path& directory, const fs::path& path) {
    auto it = path.begin();
    for (const auto& part : directory) {
        if (it == path.end()) return false;
#ifdef _WIN32
        if (CompareStringOrdinal(part.c_str(), -1, it->c_str(), -1, TRUE) != CSTR_EQUAL) return false;
#else
        if (part != *it) return false;
#endif
        ++it;
    }
    return true;
}
bool safe(const fs::path& root, const std::string& relative) {
    if (relative.empty() || relative.contains('\0') || relative.contains('\\') || relative.contains(':')) return false;
    auto file = pathFromUtf8(relative);
    if (file.empty() || file.has_root_path() || file != file.lexically_normal() || !file.has_filename()) return false;
    for (auto& segment : file) {
        auto part = utf8(segment);
        for (auto& ch : part)
            if (ch >= 'A' && ch <= 'Z') ch = char(ch + ('a' - 'A'));
        if (part == ".." || part == "." || part == ".git") return false;
    }
    std::error_code ec;
    const auto path = root / file;
    return fs::weakly_canonical(path, ec) == path && !ec && !fs::is_symlink(path, ec);
}
std::string field(const Alpha::Json::Value& record, const std::string& key) {
    if (auto* value = record.find(key)) {
        if (auto* s = value->getIf<std::string>()) return *s;
        if (auto* i = value->getIf<std::int64_t>()) return std::to_string(*i);
        if (auto* u = value->getIf<std::uint64_t>()) return std::to_string(*u);
    }
    return {};
}
std::string date(std::string text) {
    std::time_t stamp{};
    if (std::from_chars(text.data(), text.data() + text.size(), stamp).ec != std::errc{}) return text;
    std::tm utc{};
#ifdef _WIN32
    if (gmtime_s(&utc, &stamp)) return text;
#else
    if (!gmtime_r(&stamp, &utc)) return text;
#endif
    char buffer[32]{};
    std::strftime(buffer, sizeof(buffer), "%Y-%m-%dT%H:%M:%SZ", &utc);
    return buffer;
}

// The tool always receives an argument vector. Only protocol records or raw
// file bytes are returned. A server diagnostic may contain a ticket or a URL.
struct Commands {
    const fs::path& root;
    std::stop_token stop;
    Result<std::string> run(std::string name, Args options, const Args& args, bool structured = false,
                            std::string_view input = {}) const {
        if (stop.stop_requested()) return fail("Version control cancelled");
        Args command{name};
#ifdef _WIN32
        wchar_t executable[32768];
        auto* path = _wgetenv(L"PATH");
        const auto n = path && *path ? SearchPathW(path, name == "git" ? L"git.exe" : L"p4.exe", nullptr,
                                                   std::size(executable), executable, nullptr)
                                     : 0;
        if (!n || n >= std::size(executable)) return fail("Install " + name + " and add it to PATH");
        command.front() = utf8(fs::path(executable));
#endif
        if (name == "p4") {
            command.emplace_back("-r0"); // No implicit reconnect or replay of an open command.
            command.emplace_back("-vnet.maxwait=6");
        }
        command.insert(command.end(), options.begin(), options.end());
        command.insert(command.end(), args.begin(), args.end());
        std::string bytes;
        using Clock = std::chrono::steady_clock;
        const bool upload = name == "p4" && !args.empty() && (args.front() == "submit" || args.front() == "shelve");
        const auto end = Clock::now() + std::chrono::seconds(upload ? 120 : name == "p4" ? 6 : 20);
        auto stopped = [&] { return stop.stop_requested() || Clock::now() >= end; };
        const bool blob = !args.empty() && (args.front() == "cat-file" || args.front() == "print");
        auto result =
            ToolProcess{}.run(command, bytes, stopped, name, !structured, blob ? maxBytes : maxMetadata, input);
        if (stopped())
            return fail(stop.stop_requested() ? "Version control cancelled" : "Version control command timed out");
        if (!blob && bytes.size() >= maxMetadata) return fail("Version control metadata exceeds 16 MiB");
        if (structured) {
            if (!result && (bytes.contains("Connect to server failed") || bytes.contains("TCP receive failed") ||
                            bytes.contains("TCP connect to") || bytes.contains("Connection reset")))
                return fail("Perforce offline. Check P4PORT or the network connection");
            if (bytes.contains("login") || bytes.contains("P4PASSWD") || bytes.contains("password invalid"))
                if (!result || bytes.contains("\"severity\":3"))
                    return fail("Perforce session expired. Run p4 login in Terminal");
            if (bytes.contains("P4TRUST") || bytes.contains("p4 trust"))
                return fail("Check Perforce server trust in Terminal");
        }
        if (!result) return fail(result.error());
        return bytes;
    }
    Result<std::string> git(const Args& args) const {
        return run("git", {"--no-pager", "--literal-pathspecs", "--no-optional-locks", "-C", utf8(root)}, args);
    }
    Result<Records> p4(const Args& args, bool tolerateMissing = false) const {
        auto output = run("p4", {"-d", utf8(root), "-ztag", "-Mj"}, args, true);
        if (!output) return fail(output.error());
        std::string_view lines = *output;
        Records records;
        while (!lines.empty()) {
            auto line = next(lines, '\n');
            if (line.empty()) continue;
            auto record = Alpha::Json::Codec{}.parse(line);
            if (!record) return fail("Invalid response from p4. Check P4PORT and P4CLIENT");
            auto severity = field(*record, "severity");
            if (!severity.empty()) {
                if (tolerateMissing && field(*record, "generic") == "17" && severity == "2") continue;
                if (severity >= "2")
                    return fail("Perforce operation failed. Check workspace mapping, login and permissions");
            }
            records.push_back(std::move(*record));
        }
        return records;
    }
};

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
    static bool exclusive(std::string_view type) {
        const auto modifiers = type.find('+');
        return modifiers != type.npos && type.find('l', modifiers) != type.npos;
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
    static std::string stamp(const fs::path& path, const Alpha::Json::Value& record) {
        std::error_code ec;
        const auto action = field(record, "action");
        auto key = field(record, "depotFile") + "#" + field(record, "workRev") + "/";
        if (!fs::exists(path, ec)) return !ec && action.ends_with("delete") ? key + "missing" : "";
        if (ec || action.ends_with("delete") || !fs::is_regular_file(path, ec) || ec) return {};
        auto size = fs::file_size(path, ec);
        if (ec) return {};
        auto time = fs::last_write_time(path, ec);
        if (ec) return {};
        return key + std::to_string(size) + "/" + std::to_string(time.time_since_epoch().count());
    }
    static std::string escape(const fs::path& name) {
        const auto input = utf8(name);
        std::string result;
        for (auto c : input)
            switch (c) {
            case '%':
                result += "%25";
                break;
            case '#':
                result += "%23";
                break;
            case '@':
                result += "%40";
                break;
            case '*':
                result += "%2A";
                break;
            default:
                result += c;
            }
        return result;
    }
    Status verifyWorkspace() const {
        const auto info = cli.p4({"info"});
        if (!info) return fail(info.error());
        if (info->size() != 1) return fail("Cannot identify the Perforce workspace");
        const auto client = field(info->front(), "clientName");
        const auto root = field(info->front(), "clientRoot");
        if (client.empty() || client == "*unknown*" || root.empty())
            return fail("Configure P4CLIENT for this project");
        // A null client root is allowed on Windows with multiple drive mappings.
        if (root != "null") {
            const auto workspace = projectDirectory(pathFromUtf8(root));
            if (!workspace || !within(*workspace, cli.root))
                return fail("Project outside the Perforce workspace root");
        }
        if (utf8(cli.root).contains("...")) return fail("Unsupported Perforce project path");
        const auto mappings = cli.p4({"where", escape(cli.root) + "/..."}, true);
        if (!mappings) return fail(mappings.error());
        // The project may contain several independently mapped subtrees and
        // exclusions. Merely finding a client or an 'unmap' row is insufficient.
        const auto prefix = "//" + client + "/";
        for (const auto& row : *mappings) {
            if (row.find("unmap") || !field(row, "clientFile").starts_with(prefix) ||
                !field(row, "depotFile").starts_with("//")) continue;
            const auto local = pathFromUtf8(field(row, "path")).lexically_normal();
            if (within(cli.root, local)) return {};
        }
        return fail("Project not mapped in the Perforce workspace view");
    }
    Result<Snapshot> status() const {
        auto info = cli.p4({"info"});
        if (!info) return fail(info.error());
        Snapshot result{Provider::Perforce};
        if (!info->empty()) result.branch = field(info->front(), "clientName");
        if (result.branch.empty() || result.branch == "*unknown*") return fail("Configure P4CLIENT for this project");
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
                if (auto s = remember(file, row, opened && !field(row, "action").empty()); !s) return s;
                result.changes.push_back({path,
                                          field(row, "action"),
                                          {},
                                          opened,
                                          !opened,
                                          field(row, "change"),
                                          opened ? "" : stamp(file, row)});
            }
            return {};
        };
        if (auto s = list({"fstat", "-Ro", "-T", "clientFile,action,change,type,headType", scope}, true); !s)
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
        if (preview->size() != 1) return fail("File no longer pending. Refresh changes");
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
        if (done->size() != 1 || field(done->front(), "action") != expected)
            return fail("Unexpected reconcile response. Refresh before retrying");
        return remember(path, done->front(), true);
    }
    Status apply(Action action, const std::string& file, std::string_view expected, std::string_view seen) const {
        if (action == Action::Reconcile) return reconcile(file, expected, seen);
        if (action != Action::Edit && action != Action::Add) return fail("Choose a Perforce action");
        auto path = cli.root / pathFromUtf8(file);
        std::error_code ec;
        if (!fs::is_regular_file(path, ec) || ec) return fail("Expected a local file");
        auto name = escape(path);
        auto state = cli.p4({"fstat", "-T", "action,haveRev,headAction,clientFile", name}, true);
        if (!state) return fail(state.error());
        if (state->size() > 1) return fail("Ambiguous Perforce mapping");
        if (!state->empty() && !field(state->front(), "action").empty())
            return fail("File already open. Refresh changes");
        if (action == Action::Edit && (state->empty() || field(state->front(), "haveRev").empty()))
            return fail("Editing requires a mapped and synced file");
        if (action == Action::Add && !state->empty() && !field(state->front(), "headAction").ends_with("delete"))
            return fail("File already in Perforce");
        // Only open the specified file. Do not fetch, sync or revert local bytes.
        Args args = action == Action::Edit ? Args{"edit", name} : Args{"add", name};
        if (action == Action::Add && name != utf8(path)) args = {"add", "-f", utf8(path)};
        auto done = cli.p4(args);
        if (!done) return fail(done.error() + ". Refresh before retrying to check whether the file was opened");
        if (done->empty() || field(done->front(), "action").empty()) return fail("Perforce did not open this file");
        return remember(path, done->front(), true);
    }
};

struct Pending {
    Commands cli;
    struct Open {
        std::string path, action, stamp;
    };
    Result<std::map<std::string, Open>> opened(const std::string& id) const {
        Args args{"fstat", "-Ro", "-T", "depotFile,clientFile,action,change,workRev,haveRev,type"};
        if (id != "default") args.insert(args.end(), {"-e", id});
        args.push_back(Perforce::escape(cli.root) + "/...");
        auto files = cli.p4(args, true);
        if (!files) return fail(files.error());
        std::map<std::string, Open> result;
        for (const auto& row : *files) {
            if (field(row, "change") != id) continue;
            auto file = pathFromUtf8(field(row, "clientFile"));
            auto path = utf8(file.lexically_relative(cli.root));
            auto depot = field(row, "depotFile");
            if (!safe(cli.root, path) || path.contains("...") || !depot.starts_with("//") ||
                depot.find_first_of("\r\n\t") != depot.npos)
                return fail("Unsafe Perforce mapping");
            auto stamp = Perforce::stamp(file, row);
            if (!stamp.empty()) stamp += "/" + field(row, "type") + "/" + field(row, "haveRev");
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
            return cl;
        }
        if (cl.id != id || field(meta, "status") != "pending") return fail("Unknown Perforce change status");
        cl.stamp = utf8(cli.root) + "\n" + field(where, "serverAddress") + "\n" + field(meta, "time");
        if (meta.find("shelved")) {
            cl.shelved = true;
            auto shelf = cli.p4({"describe", "-s", "-S", id});
            if (!shelf) return fail(shelf.error());
            if (shelf->size() != 1) return fail("Cannot identify shelf");
            for (unsigned i = 0;; ++i) {
                auto suffix = std::to_string(i), depot = field(shelf->front(), "depotFile" + suffix);
                if (depot.empty()) break;
                cl.shelfStamp += depot + "#" + field(shelf->front(), "rev" + suffix) + "/" +
                                 field(shelf->front(), "action" + suffix) + "/" +
                                 field(shelf->front(), "digest" + suffix) + "\n";
            }
            if (cl.shelfStamp.empty()) return fail("Cannot identify shelf");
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
        std::vector<fs::path> exclusiveFiles;
        auto current = inspect(expected.id, action == Publish::Submit ? &exclusiveFiles : nullptr);
        if (!current) return fail(current.error());
        if (current->submitted || current->paths.empty() || *current != expected)
            return fail("Changelist or workspace changed. Check and confirm again");
        if (current->shelved) return fail("Existing shelf preserved. Manage it in P4V first");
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
        std::ifstream in(file, std::ios::binary);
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
    Commands cli{root_, cancel_};
    return *backend == Provider::Git ? Git{cli}.apply(action, path) : Perforce{cli}.apply(action, path, expected, seen);
}
} // namespace Editor::Vcs
