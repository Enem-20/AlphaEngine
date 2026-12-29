#pragma once
#include "Repository.hpp"
#include <Alpha/Engine/SaveFile.hpp>
#include <charconv>
#include <cstdlib>

namespace Editor::Vcs {
struct PerforceConfig {
    std::string port, user, client;

    static bool identifier(std::string_view text) {
        return !text.empty() && text.size() <= 128 && !text.starts_with('-') && !text.contains("..") &&
               text.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789._-") == text.npos;
    }
    // Only network endpoints. In particular a project must never select the
    // 'rsh:command' transport, which starts a process on the workstation.
    static bool endpoint(std::string_view text) {
        if (text.starts_with("ssl:") || text.starts_with("tcp:")) text.remove_prefix(4);
        const auto colon = text.rfind(':');
        if (colon == text.npos || colon + 1 == text.size()) return false;
        auto host = text.substr(0, colon);
        auto first = text.data() + colon + 1, end = text.data() + text.size();
        unsigned port{};
        auto [p, error] = std::from_chars(first, end, port);
        if (error != std::errc{} || p != end || port < 1 || port > 65535) return false;
        if (host.starts_with('[') && host.ends_with(']')) {
            host = host.substr(1, host.size() - 2);
            return host.contains(':') && host.find_first_not_of("0123456789abcdefABCDEF:.") == host.npos;
        }
        const bool shell = host.size() == 3 && (host[0] == 'r' || host[0] == 'R') &&
                           (host[1] == 's' || host[1] == 'S') && (host[2] == 'h' || host[2] == 'H');
        return identifier(host) && !shell;
    }
    Status validate(bool required = true) const {
        using Alpha::Engine::fail;
        if ((required || !port.empty()) && !endpoint(port)) return fail("Use host:port or ssl:host:port for P4PORT");
        if ((required || !user.empty()) && !identifier(user))
            return fail("Use letters, digits, dots, _ or - for P4USER");
        if ((required || !client.empty()) && !identifier(client)) return fail("Enter a valid Perforce workspace name");
        return {};
    }
};

// Retain unrelated lines, including comments and P4IGNORE, and preserve
// line endings. Never expose passwords or save them back to the project.
class ProjectConfig {
    using Path = std::filesystem::path;
    std::string original_, rest_;
    bool present_{}, secret_{};
    static std::string_view trim(std::string_view text) {
        auto start = text.find_first_not_of(" \t\r\n");
        if (start == text.npos) return {};
        return text.substr(start, text.find_last_not_of(" \t\r\n") - start + 1);
    }
    Status parse() {
        std::string_view lines = original_;
        while (!lines.empty()) {
            const auto end = lines.find('\n');
            auto line = lines.substr(0, end == lines.npos ? lines.size() : end + 1);
            lines.remove_prefix(line.size());
            auto eq = line.find('=');
            auto key = trim(line.substr(0, eq));
            auto value = eq == line.npos ? std::string_view{} : trim(line.substr(eq + 1));
            if (key == "P4PORT")
                config.port = value;
            else if (key == "P4USER")
                config.user = value;
            else if (key == "P4CLIENT")
                config.client = value;
            else if (key == "P4PASSWD")
                secret_ = true;
            else
                rest_ += line;
        }
        if (secret_) original_.clear();
        return config.validate(false);
    }

  public:
    Path file;
    PerforceConfig config;

    static Path name() {
        if (const char* env = std::getenv("P4CONFIG"); env && *env) {
            Path value(env);
            if (!value.has_parent_path() && value != "." && value != "..") return value;
        }
        return ".p4config";
    }

    static Result<ProjectConfig> read(Path root, bool ancestors = false, const Path& leaf = name()) {
        namespace fs = std::filesystem;
        using Alpha::Engine::fail;
        ProjectConfig item;
        if (leaf.empty() || leaf.has_parent_path() || leaf == "." || leaf == ".." || leaf == ".git")
            return fail("Invalid P4CONFIG filename");
        for (;;) {
            item.file = root / leaf;
            std::error_code ec;
            auto status = fs::symlink_status(item.file, ec);
            if (status.type() == fs::file_type::not_found) {
                if (!ancestors || !root.has_parent_path() || root.parent_path() == root.root_path()) return item;
                root = root.parent_path();
                continue;
            }
            if (ec || !fs::is_regular_file(status) || fs::file_size(item.file, ec) > 65536 || ec)
                return fail("Expected a regular P4CONFIG file under 64 KiB");
            auto bytes = Alpha::Engine::readDocumentFile(item.file);
            if (!bytes || bytes->contains('\0')) return fail("Cannot read P4CONFIG");
            item.present_ = true;
            item.original_ = std::move(*bytes);
            if (auto s = item.parse(); !s) return fail(s.error());
            return item;
        }
    }
    Status unchanged() const {
        using Alpha::Engine::fail;
        if (secret_) return fail("Remove P4PASSWD from P4CONFIG and use p4 login");
        const auto leaf = file.filename();
        auto name = leaf.generic_u8string();
        if (!name.starts_with(u8"p4") && !name.starts_with(u8"P4") && !name.starts_with(u8".p4") &&
            !name.starts_with(u8".P4"))
            return fail("Use a dedicated P4CONFIG filename beginning with p4 or .p4");
        if (present_ && !original_.empty() && config.client.empty() && config.port.empty() && config.user.empty() &&
            !original_.contains("P4IGNORE"))
            return fail("Cannot replace an unrelated file with Perforce settings");
        auto now = read(file.parent_path(), false, leaf);
        if (!now || present_ != now->present_ || original_ != now->original_)
            return fail("P4CONFIG changed. Reopen Setup before saving");
        return {};
    }
    Status save(const PerforceConfig& value) const {
        if (auto s = value.validate(); !s) return s;
        if (auto s = unchanged(); !s) return s;
        std::string eol = original_.contains("\r\n") ? "\r\n" : "\n";
        auto contents = rest_;
        if (!contents.empty() && !contents.ends_with('\n')) contents += eol;
        contents += "P4PORT=" + value.port + eol + "P4USER=" + value.user + eol + "P4CLIENT=" + value.client + eol;
        if (contents.size() > 65536) return Alpha::Engine::fail("P4CONFIG exceeds 64 KiB");
        return present_ ? Alpha::Engine::writeDocumentFile(file, contents)
                        : Alpha::Engine::createDocumentFile(file, contents);
    }
};
} // namespace Editor::Vcs
