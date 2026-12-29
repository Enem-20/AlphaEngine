#pragma once
#include "DepotView.hpp"
#include "RepositoryCommands.hpp"
#include <algorithm>

namespace Editor::Vcs {
// Only local repository metadata is writable. No checkout, fetch, staging,
// deletion or publication is part of setup, including the verification paths.
struct GitSettings {
    bool initialized{};
    std::string origin;
    bool operator==(const GitSettings&) const = default;

    static bool address(std::string_view value) {
        if (value.empty() || value.size() > 4096 || value.front() == '-' || value.contains("::") ||
            value.find_first_of("?#") != value.npos ||
            std::ranges::any_of(value, [](unsigned char c) { return c < 32 || c == 127; }))
            return false;
        if (value.starts_with("file:///") || value.starts_with('/') ||
            (value.size() > 3 && value[1] == ':' && (value[2] == '/' || value[2] == '\\')))
            return !value.contains('@');
        if (value.contains(' ') || value.contains('\\')) return false;
        const bool ssh = value.starts_with("ssh://");
        if (value.starts_with("https://") || value.starts_with("http://") || ssh) {
            value.remove_prefix(value.find("://") + 3);
            const auto slash = value.find('/');
            if (!slash || slash == value.npos || slash + 1 == value.size()) return false;
            value = value.substr(0, slash);
            if (!value.contains('@')) return true;
            if (!ssh) return false;
        } else {
            auto colon = value.find(':');
            if (!colon || colon == value.npos || colon + 1 == value.size() || !value.substr(0, colon).contains('@'))
                return false;
            value = value.substr(0, colon);
        }
        const auto at = value.find('@');
        return PerforceConfig::identifier(value.substr(0, at)) && value.size() > at + 1 &&
               !value.substr(at + 1).contains('@') && !value.substr(at + 1).starts_with('-');
    }
    static Result<GitSettings> read(const cli::Commands& commands) {
        using Alpha::Engine::fail;
        namespace fs = std::filesystem;
        if (std::getenv("GIT_DIR") || std::getenv("GIT_WORK_TREE") || std::getenv("GIT_COMMON_DIR"))
            return fail("Unset Git directory overrides before using Setup");
        std::error_code ec;
        auto path = commands.root / ".git";
        auto marker = fs::symlink_status(path, ec);
        if (marker.type() == fs::file_type::not_found) {
            for (auto dir = commands.root.parent_path(); !dir.empty(); dir = dir.parent_path()) {
                const auto parent = dir / ".git";
                if (fs::exists(parent, ec) && (!fs::is_directory(parent, ec) || !fs::is_empty(parent, ec)))
                    return fail("Open the parent repository to change its origin");
                if (ec) return fail("Cannot check parent repository");
                if (dir == dir.root_path()) break;
            }
            auto version = commands.git({"--version"});
            if (!version) return fail(version.error());
            return GitSettings{};
        }
        if (ec || fs::is_symlink(marker)) return fail("Unsafe Git metadata path");
        auto prefix = commands.git({"rev-parse", "--show-prefix"});
        if (!prefix) return fail(prefix.error());
        cli::strip(*prefix);
        if (!prefix->empty()) return fail("Open the repository root to edit origin");
        auto names = commands.git({"remote"});
        if (!names) return fail(names.error());
        std::string_view list = *names;
        while (!list.empty()) {
            auto name = cli::next(list, '\n');
            cli::strip(name);
            if (name != "origin") continue;
            auto url = commands.git({"config", "--local", "--get-all", "remote.origin.url"});
            auto push = commands.git({"remote", "get-url", "--push", "--all", "origin"});
            if (!url || !push) return fail("Cannot read the local origin. Check git remote in Terminal");
            cli::strip(*url);
            cli::strip(*push);
            if (*url != *push || !address(*url))
                return fail("Complex origin or embedded credentials. Manage origin in Terminal");
            return GitSettings{true, std::move(*url)};
        }
        return GitSettings{true};
    }
    Status apply(const cli::Commands& commands, const std::string& value) const {
        using Alpha::Engine::fail;
        if ((!value.empty() && !address(value)) || (initialized && value.empty()))
            return fail("Use an HTTPS or SSH URL without credentials, or an absolute local path");
        auto before = read(commands);
        if (!before) return fail(before.error());
        if (*before != *this) return fail("Git settings changed. Reopen Setup before saving");
        if (!initialized) {
            auto init = commands.git({"init", "--quiet"});
            if (!init) return fail(init.error());
        }
        if (origin == value) return {};
        auto saved = commands.git({"remote", origin.empty() ? "add" : "set-url", "origin", value});
        if (!saved) return fail(initialized ? saved.error() : "Git initialized. Reopen Setup to add origin");
        return {};
    }
};

struct WorkspaceSettings {
    PerforceConfig config;
    std::string depot{"//depot/..."};

    bool mapping() const {
        std::string_view parts = depot;
        if (!parts.starts_with("//") || !parts.ends_with("/...") || parts.size() < 7) return false;
        parts.remove_prefix(2);
        parts.remove_suffix(4);
        if (parts.empty() || parts.ends_with('/')) return false;
        while (!parts.empty()) {
            auto name = cli::next(parts, '/');
            if (!DepotView::validSegment(name)) return false;
        }
        return true;
    }
    Status create(const cli::Commands& commands) const {
        using Alpha::Engine::fail;
        auto path = commands.root;
        path.make_preferred();
        const auto raw = path.u8string();
        const std::string local(raw.begin(), raw.end());
        if (local.find_first_of("\r\n\t\"#@*%") != local.npos || local.contains("...") || !mapping())
            return fail("Use a simple project path and a single view such as //depot/game/...");
        const std::string form = "Client:\t" + config.client + "\nOwner:\t" + config.user + "\nRoot:\t" + local +
                                 "\nOptions:\tnoallwrite noclobber nocompress unlocked nomodtime normdir\n"
                                 "LineEnd:\tlocal\nView:\n\t" +
                                 depot + " //" + config.client + "/...\n";
        // Reject existing workspaces, even those owned by the same user.
        auto matches = commands.p4({"clients", "-E", config.client, "-m", "1"}, true);
        if (!matches) return fail(matches.error());
        if (!matches->empty()) return fail("Workspace already exists. Test it or choose another name");
        auto result = commands.run("p4", {"-d", cli::utf8(path)}, {"client", "-i"}, false, form);
        if (!result) return fail("Creation not confirmed. Test workspace before retrying");
        return {};
    }
    Status apply(const cli::Commands& base, const ProjectConfig& source, bool save, bool newClient) const {
        using Alpha::Engine::fail;
        if (auto s = config.validate(); !s) return s;
        if (source.file.parent_path() != base.root || (newClient && !save))
            return fail("Invalid workspace setup request");
        if (save)
            if (auto s = source.unchanged(); !s) return s;
        cli::Commands commands{base.root, base.stop, &config};
        if (newClient)
            if (auto s = create(commands); !s) return s;
        if (auto s = commands.verifyWorkspace(); !s) {
            if (newClient) return fail("Workspace created. Check its mapping, then use Save existing");
            return s;
        }
        if (!save) return {};
        if (base.stop.stop_requested()) return fail("Check the workspace before retrying");
        if (auto s = source.save(config); !s) {
            if (newClient) return fail("Workspace created. Reopen Setup to save the project settings");
            return s;
        }
        return {};
    }
};
} // namespace Editor::Vcs
