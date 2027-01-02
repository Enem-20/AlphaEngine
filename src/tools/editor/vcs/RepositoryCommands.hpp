#pragma once
#include "Repository.hpp"
#include "PerforceConfig.hpp"
#include "../core/ToolProcess.hpp"
#include <Alpha/Json/Json.hpp>
#include <charconv>
#include <ctime>
#include <optional>

namespace Editor::Vcs::cli {
using Alpha::Engine::fail;
namespace fs = std::filesystem;
using Args = std::vector<std::string>;
using Records = std::vector<Alpha::Json::Value>;
constexpr std::size_t maxBytes = 64 * 1024 * 1024, maxMetadata = 16 * 1024 * 1024;
inline std::string utf8(const fs::path& path) {
    const auto s = path.generic_u8string();
    return {reinterpret_cast<const char*>(s.data()), s.size()};
}
inline std::string next(std::string_view& text, char delim = '\0') {
    auto end = text.find(delim);
    auto part = text.substr(0, end);
    text = end == text.npos ? std::string_view{} : text.substr(end + 1);
    return std::string(part);
}
inline void strip(std::string& text) {
    while (!text.empty() && (text.back() == '\n' || text.back() == '\r'))
        text.pop_back();
}
inline Result<fs::path> projectDirectory(const fs::path& path) {
    std::error_code ec;
    auto root = fs::canonical(path, ec);
    if (ec || !fs::is_directory(root, ec) || ec) return fail("Invalid project root");
    return root;
}
// A 'where' path may end in a wildcard or refer to a directory not synced yet.
// Compare components without resolving that suffix on disk.
inline bool within(const fs::path& directory, const fs::path& path) {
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
inline bool localSettings(const fs::path& name) {
    return within(ProjectConfig::name(), name) || within(".p4config", name) ||
           within(".p4tickets", name) || within(".p4trust", name);
}
// Historical entries refer only to immutable repository objects. Their
// working paths may be absent or have become directories or symlinks.
inline bool safeRelative(const std::string& relative) {
    if (relative.empty() || relative.contains('\0') || relative.contains('\\') || relative.contains(':')) return false;
    auto file = pathFromUtf8(relative);
    if (file.empty() || file.has_root_path() || file != file.lexically_normal() || !file.has_filename()) return false;
    for (auto& segment : file) {
        auto part = utf8(segment);
        for (auto& ch : part)
            if (ch >= 'A' && ch <= 'Z') ch = char(ch + ('a' - 'A'));
        if (part == ".." || part == "." || part == ".git") return false;
    }
    return true;
}
inline bool safe(const fs::path& root, const std::string& relative) {
    if (!safeRelative(relative)) return false;
    std::error_code ec;
    const auto path = root / pathFromUtf8(relative);
    return fs::weakly_canonical(path, ec) == path && !ec && !fs::is_symlink(path, ec);
}
inline std::string field(const Alpha::Json::Value& record, const std::string& key) {
    if (auto* value = record.find(key)) {
        if (auto* s = value->getIf<std::string>()) return *s;
        if (auto* i = value->getIf<std::int64_t>()) return std::to_string(*i);
        if (auto* u = value->getIf<std::uint64_t>()) return std::to_string(*u);
    }
    return {};
}
inline std::string date(std::string text) {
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

inline std::string escape(const fs::path& name) {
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

// The tool always receives an argument vector. Only protocol records or raw
// file bytes are returned. A server diagnostic may contain a ticket or a URL.
// A failed p4 -Mj invocation can still carry the server's actual diagnostic.
// Never print raw process output, login data or unstructured records.
inline std::string diagnostic(const Alpha::Json::Value& record) {
    auto message = field(record, "data");
    strip(message);
    if (message.empty() || message.size() > 4096 || message.contains("P4PASSWD") || message.contains("P4TICKETS"))
        return "Perforce operation failed. Check workspace mapping, login and permissions";
    for (char& c : message) if (static_cast<unsigned char>(c) < 32) c = ' ';
    return "Perforce: " + message;
}

struct CommandTimeout {
    int total, network;
    static CommandTimeout forCommand(std::string_view tool, const Args& args, bool batch = false) {
        if (tool != "p4") return {20, 0};
        const std::string_view op = args.empty() ? std::string_view{} : args.front();
        // Directory lookups run in the background. Allow the CLI time to
        // report network failures before the outer process deadline.
        if (op == "depots" || op == "clients" || op == "users") return {20, 15};
        if (op == "submit" || op == "shelve" || op == "reshelve") return {120, 6};
        // Get Latest can transfer large binary assets. Still bound network
        // stalls separately, with no automatic replay after a partial sync.
        if (op == "sync") return batch ? CommandTimeout{1800, 30} : CommandTimeout{120, 15};
        if (op == "diff" || (batch && op == "fstat")) return {120, 15};
        return {6, 6};
    }
};

struct Commands {
    const fs::path& root;
    std::stop_token stop;
    const PerforceConfig* overrideConfig{};
    mutable std::optional<PerforceConfig> settings{};

    Status verifyWorkspace(Alpha::Json::Value* details = nullptr) const {
        auto info = p4({"info"});
        if (!info) return fail(info.error());
        if (info->size() != 1) return fail("Cannot identify the Perforce workspace");
        const auto client = field(info->front(), "clientName");
        const auto base = field(info->front(), "clientRoot");
        if (client.empty() || client == "*unknown*" || base.empty())
            return fail("Configure P4CLIENT for this project");
        if (overrideConfig && client != overrideConfig->client) return fail("Unexpected Perforce workspace");
        // A null client root is allowed on Windows with multiple drive mappings.
        if (base != "null") {
            const auto workspace = projectDirectory(pathFromUtf8(base));
            if (!workspace || !within(*workspace, root))
                return fail("Project outside the Perforce workspace root");
        }
        if (utf8(root).contains("...")) return fail("Unsupported Perforce project path");
        const auto mappings = p4({"where", escape(root) + "/..."}, true);
        if (!mappings) return fail(mappings.error());
        // The project may contain several independently mapped subtrees and
        // exclusions. Merely finding a client or an 'unmap' row is insufficient.
        const auto prefix = "//" + client + "/";
        for (const auto& row : *mappings) {
            if (row.find("unmap") || !field(row, "clientFile").starts_with(prefix) ||
                !field(row, "depotFile").starts_with("//")) continue;
            const auto local = pathFromUtf8(field(row, "path")).lexically_normal();
            if (within(root, local)) {
                if (details) *details = std::move(info->front());
                return {};
            }
        }
        return fail("Project not mapped in the Perforce workspace view");
    }
    Result<std::string> run(std::string name, Args options, const Args& args, bool structured = false,
                            std::string_view input = {}) const {
        if (stop.stop_requested()) return fail("Version control cancelled");
        Args command{name};
        const auto timeout = CommandTimeout::forCommand(name, args, !input.empty());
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
            command.emplace_back("-vnet.maxwait=" + std::to_string(timeout.network));
            // Pin one configuration per request, including multi-step operations.
            // The user's global P4CONFIG need not be changed by the editor.
            if (!overrideConfig && !settings) {
                auto current = ProjectConfig::read(root, true);
                if (!current) return fail(current.error());
                settings = std::move(current->config);
            }
            const auto& config = overrideConfig ? *overrideConfig : *settings;
            if (overrideConfig)
                if (auto s = config.validate(); !s) return fail(s.error());
            if (!config.port.empty()) command.insert(command.end(), {"-p", config.port});
            if (!config.user.empty()) command.insert(command.end(), {"-u", config.user});
            if (!config.client.empty()) command.insert(command.end(), {"-c", config.client});
        }
        command.insert(command.end(), options.begin(), options.end());
        command.insert(command.end(), args.begin(), args.end());
        std::string bytes;
        using Clock = std::chrono::steady_clock;
        const auto end = Clock::now() + std::chrono::seconds(timeout.total);
        auto stopped = [&] { return stop.stop_requested() || Clock::now() >= end; };
        const bool blob = !args.empty() && (args.front() == "cat-file" || args.front() == "print");
        auto result =
            ToolProcess{}.run(command, bytes, stopped, name, !structured, blob ? maxBytes : maxMetadata, input);
        if (stop.stop_requested()) return fail("Version control cancelled");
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
            if (!result) {
                std::string_view lines = bytes;
                while (!lines.empty()) {
                    auto record = Alpha::Json::Codec{}.parse(next(lines, '\n'));
                    if (record && field(*record, "severity") >= "2") return fail(diagnostic(*record));
                }
            }
        }
        if (!result && Clock::now() >= end) {
            if (name == "p4" && !args.empty())
                return fail("p4 " + args.front() + " timed out after " + std::to_string(timeout.total) + " s");
            return fail("Version control command timed out");
        }
        if (!result) return fail(result.error());
        return bytes;
    }
    Result<std::string> git(const Args& args) const {
        return run("git", {"--no-pager", "--literal-pathspecs", "--no-optional-locks", "-C", utf8(root)}, args);
    }
    // An empty -x list must never become an unscoped workspace command.
    Result<Records> p4Files(const Args& args, std::string_view files) const {
        if (files.empty()) return fail("Expected a Perforce file list");
        return p4(args, false, nullptr, files);
    }
    Result<Records> p4(const Args& args, bool tolerateMissing = false, std::size_t* missing = nullptr,
                       std::string_view files = {}) const {
        if (missing) *missing = 0;
        Args options{"-d", utf8(root), "-ztag", "-Mj"};
        if (!files.empty()) options.insert(options.end(), {"-x", "-"});
        auto output = run("p4", std::move(options), args, true, files);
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
                if (tolerateMissing && field(*record, "generic") == "17" && severity == "2") {
                    if (missing) ++*missing;
                    continue;
                }
                if (severity >= "2") return fail(diagnostic(*record));
            }
            records.push_back(std::move(*record));
        }
        return records;
    }
};

} // namespace Editor::Vcs::cli
