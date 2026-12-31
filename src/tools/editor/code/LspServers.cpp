#include "LspServers.hpp"
#include "ClangdDatabase.hpp"
#include "ClangdJobs.hpp"
#include "../project/EditorProject.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <cstdlib>
#include <string_view>

#if !defined(_WIN32)
#include <unistd.h>
#endif

namespace Editor {
namespace {
using Path = std::filesystem::path;
using Text = std::basic_string_view<Path::value_type>;

Text environment(const char* name) {
#if defined(_WIN32)
    auto value = _wgetenv(Path(name).c_str());
#else
    auto value = std::getenv(name);
#endif
    return value ? Text(value) : Text{};
}

std::string utf8(const Path& path) {
    auto text = path.generic_u8string();
    return {reinterpret_cast<const char*>(text.data()), text.size()};
}

Path executable(Path path) {
    if (!path.is_absolute()) return {};
#if defined(_WIN32)
    if (!path.has_extension()) path += ".exe";
    auto extension = path.extension().native();
    for (auto& c : extension)
        if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
    if (extension != L".exe") return {};
#else
    if (access(path.c_str(), X_OK)) return {};
#endif
    std::error_code ec;
    return std::filesystem::is_regular_file(path, ec) ? path : Path{};
}

Path projectRoot(Path build) {
    if (build.is_relative()) {
        std::error_code ec;
        auto cwd = std::filesystem::current_path(ec);
        if (ec) return {};
        build = (cwd / build).lexically_normal();
    }
    for (auto dir = build; dir.has_relative_path(); dir = dir.parent_path()) {
        if (dir.filename() == "build") return dir.parent_path();
        std::error_code ec;
        if (std::filesystem::is_regular_file(dir / "CMakeLists.txt", ec)) return dir;
    }
    return build;
}

bool within(const Path& file, const Path& directory) {
    if (directory.empty()) return false;
    std::error_code ec;
    auto target = std::filesystem::canonical(file, ec);
    if (ec) return false;
    const auto base = std::filesystem::weakly_canonical(directory, ec);
    if (ec) return false;
    for (auto dir = target.parent_path(); dir.has_relative_path(); dir = dir.parent_path()) {
        if (dir == base) return true;
#if defined(_WIN32)
        if (std::filesystem::equivalent(dir, base, ec)) return true;
#endif
    }
    return false;
}

bool fromProject(const Path& file, const Path& root) {
    if (root.empty()) return false;
    return std::ranges::starts_with(file.lexically_normal(), root) || within(file, root);
}

Path searchPath(const Path& name, const Path& project) {
#if defined(_WIN32)
    constexpr auto separator = L';';
#else
    constexpr auto separator = ':';
#endif
    auto paths = environment("PATH");
    while (!paths.empty()) {
        const auto end = paths.find(separator);
        auto part = paths.substr(0, end);
        if (part.size() > 1 && part.front() == '"' && part.back() == '"') part = part.substr(1, part.size() - 2);
        Path directory(part);
        if (directory.is_absolute()) {
            auto file = executable(directory / name);
            if (!file.empty() && !fromProject(file, project)) return file;
        }
        if (end == paths.npos) break;
        paths.remove_prefix(end + 1);
    }
    return {};
}

using Version = std::array<unsigned, 3>;

Version extensionVersion(std::string_view name) {
    constexpr std::string_view prefix = "sumneko.lua-";
    if (!name.starts_with(prefix)) return {};
    name.remove_prefix(prefix.size());
    Version version{};
    for (std::size_t i = 0; i < version.size(); ++i) {
        if (i && !name.starts_with('.')) return {};
        if (i) name.remove_prefix(1);
        auto [end, error] = std::from_chars(name.data(), name.data() + name.size(), version[i]);
        if (error != std::errc{}) return {};
        name.remove_prefix(end - name.data());
    }
    return name.empty() || name.front() == '-' ? version : Version{};
}

Path luaExtension(const Path& project) {
#if defined(_WIN32)
    const Path home(environment("USERPROFILE"));
#else
    const Path home(environment("HOME"));
#endif
    if (!home.is_absolute()) return {};
    const auto directory = home / ".vscode/extensions";
    std::error_code ec;
    Path best;
    Version newest{};
    for (std::filesystem::directory_iterator i(directory, ec), end; !ec && i != end; i.increment(ec)) {
        const auto version = extensionVersion(utf8(i->path().filename()));
        if (version <= newest || i->is_symlink(ec)) continue;
        auto file = executable(i->path() / "server/bin/lua-language-server");
        if (file.empty() || !within(file, i->path()) || fromProject(file, project)) continue;
        newest = version;
        best = std::move(file);
    }
    return best;
}

Path resolve(const char* variable, const char* command, const Path& build) {
    const auto override = environment(variable);
    if (!override.empty()) {
        Path file(override);
        return file.has_parent_path() ? executable(file) : searchPath(file, projectRoot(build));
    }
#if defined(ALPHA_EDITOR_SLANGD)
    if (std::string_view(command) == "slangd") {
        constexpr std::string_view bundled = ALPHA_EDITOR_SLANGD;
        auto file =
            executable(Path(std::u8string_view(reinterpret_cast<const char8_t*>(bundled.data()), bundled.size())));
        if (!file.empty()) return file;
    }
#endif
    const auto root = projectRoot(build);
    auto file = searchPath(command, root);
    if (file.empty() && std::string_view(command) == "lua-language-server") return luaExtension(root);
    return file;
}

}

LspLanguage lspLanguage(const Path& file) {
    auto ext = file.extension().u8string();
    for (auto& c : ext)
        if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
    if (ext == u8".lua") return LspLanguage::Lua;
    if (ext == u8".slang" || ext == u8".slangh") return LspLanguage::Slang;
    constexpr std::u8string_view cpp[]{u8".c",  u8".cc",  u8".cpp", u8".cxx", u8".h",
                                       u8".hh", u8".hpp", u8".hxx", u8".inl", u8".inc"};
    return std::ranges::contains(cpp, ext) ? LspLanguage::Cpp : LspLanguage::None;
}

Alpha::Json::Object lspSettings(LspLanguage language, const Path& root, const Path& build) {
    using namespace Alpha::Json;
    if (language == LspLanguage::Lua) {
        Object workspace{{"checkThirdParty", false}, {"ignoreDir", Array{"build", "external", ".git", "backups"}}};
        std::error_code ec;
        if (std::filesystem::is_directory(build / "lua", ec)) workspace["library"] = Array{utf8(build / "lua")};
        Object lua{{"runtime", Object{{"version", "LuaJIT"}}},
                   {"hint", Object{{"enable", true}, {"setType", true}, {"paramName", "Disable"}}},
                   {"workspace", std::move(workspace)},
                   {"diagnostics", Object{{"globals", Array{"self", "state", "editor"}}}}};
        return {{"Lua", std::move(lua)}};
    }
    if (language != LspLanguage::Slang) return {};
    Array includes;
    auto include = [&](const Path& dir) {
        std::error_code ec;
        if (std::filesystem::is_directory(dir, ec)) includes.emplace_back(utf8(dir));
    };
    EditorProject game;
    game.build = build;
    if (game.readManifest() && !game.sdk.empty()) include(Path(game.sdk) / "lib/cmake/AlphaEngine/scripts");
    include(root / "assets/shaders/modules");
    include(root / "assets/shaders");
    return {{"slang.additionalSearchPaths", std::move(includes)}, {"slang.searchInAllWorkspaceDirectories", false},
            {"slang.inlayHints.deducedTypes", true}, {"slang.inlayHints.parameterNames", false}};
}

bool builtinCpp() { return environment("ALPHA_CLANGD").empty(); }

LspServer lspServer(LspLanguage language, const Path& build) {
    switch (language) {
    case LspLanguage::Cpp: {
        if (builtinCpp()) return {};
        const auto* setting = std::getenv("ALPHA_CLANGD_JOBS");
        const auto jobs = clangdJobs(setting ? setting : "");
        LspServer server{resolve("ALPHA_CLANGD", "clangd", build),
                         {"--header-insertion=iwyu", "--header-insertion-decorators=0",
                          "--completion-style=detailed", "--log=error",
                          "-j=" + std::to_string(jobs),
                          "--pch-storage=disk", "--use-dirty-headers", "--enable-config=false", "--background-index"},
                         "clangd (" + std::to_string(jobs) + (jobs == 1 ? " thread)" : " threads)"),
                         LspLaunch::PreferJemalloc};
        if (auto value = std::getenv("ALPHA_CLANGD_JEMALLOC"); value && std::string_view(value) == "0")
            server.launch = LspLaunch::Default;
        if (!build.empty()) server.prepare = ClangdDatabase(build);
        return server;
    }
    case LspLanguage::Lua:
        return {resolve("ALPHA_LUALS", "lua-language-server", build), {}, "LuaLS"};
    case LspLanguage::Slang:
        return {resolve("ALPHA_SLANGD", "slangd", build), {}, "slangd"};
    case LspLanguage::None:
        return {};
    }
    return {};
}
}
