#pragma once

#include <Alpha/Contracts/IO.hpp>
#include "EditorProject.hpp"
#include "IncludeDirective.hpp"
#include "Utf8.hpp"
#include <algorithm>
#include <vector>
#if __has_include(<AlphaEditorSystemIncludes.hpp>)
#include <AlphaEditorSystemIncludes.hpp>
#endif

namespace Editor {
struct HeaderNavigation {
  private:
    using Path = std::filesystem::path;

    static Path decode(std::string_view text) {
        if (text.empty() || text.size() > 8192) return {};
        auto rest = text;
        char32_t point{};
        while (!rest.empty())
            if (!Utf8::next(rest, point) || point < 32) return {};
        std::u8string name(reinterpret_cast<const char8_t*>(text.data()), text.size());
        std::ranges::replace(name, u8'\\', u8'/');
        if (name.starts_with(u8"//")) return {};
#if defined(_WIN32)
        if (name.find(u8':', 2) != name.npos) return {};
#else
        if (name.contains(u8':')) return {};
#endif
        return Path(name);
    }
    static bool absolute(const Path& path) {
        if (!path.is_absolute() || !path.has_relative_path()) return false;
        const auto& name = path.native();
        if (name.contains(Path::value_type{})) return false;
#if defined(_WIN32)
        if (name[1] != L':' || name.find(L':', 2) != name.npos) return false;
#endif
        return true;
    }
    static const auto& system() {
        static const auto directories = [] {
            std::vector<Path> paths;
#if __has_include(<AlphaEditorSystemIncludes.hpp>)
            auto text = editorSystemIncludes;
            while (!text.empty()) {
                const auto end = text.find('\n');
                auto path = decode(text.substr(0, end));
                if (absolute(path)) paths.push_back(std::move(path));
                if (end == text.npos) break;
                text.remove_prefix(end + 1);
            }
#endif
            return paths;
        }();
        return directories;
    }
    static Path root(const Path& path) {
        if (!absolute(path)) return {};
        std::error_code ec;
        auto dir = std::filesystem::canonical(path, ec);
        return !ec && absolute(dir) && std::filesystem::is_directory(dir, ec) ? dir : Path{};
    }

    Path project_ = root(project.root);
    Path sdk_ = root(decode(project.sdk));

    static bool inside(const Path& dir, const Path& path) {
        if (dir.empty()) return false;
        const auto relative = path.lexically_relative(dir);
        return !relative.empty() && *relative.begin() != "..";
    }
    bool external(const Path& path) const {
        return inside(sdk_, path) || std::ranges::any_of(system(), [&](const Path& dir) { return inside(dir, path); });
    }
    bool trusted(const Path& path) const {
        return inside(project_, path) || external(path);
    }
    Path file(const Path& path) const {
        if (!absolute(path) || !trusted(path.lexically_normal())) return {};
        std::error_code ec;
        auto resolved = std::filesystem::canonical(path, ec);
        if (ec || !trusted(resolved) || !std::filesystem::is_regular_file(resolved, ec)) return {};
        return resolved;
    }
    Path find(const Path& from, const Path& name, bool angled) const {
        if (name.empty()) return {};
        if (name.has_root_path()) return file(name);
        auto lookup = [&](const Path& dir) {
            if (!absolute(dir) || !trusted(dir.lexically_normal())) return Path{};
            return file(dir / name);
        };
        if (!angled)
            if (auto result = lookup(from.parent_path()); !result.empty()) return result;
        std::error_code ec;
        const auto options = file(project.build / "alpha-reflection-CXX");
        if (!options.empty() && std::filesystem::file_size(options, ec) <= 65536 && !ec) {
            Alpha::IO::InputFile input(options);
            for (std::string line; Alpha::IO::getline(input, line);) {
                if (!line.starts_with('I')) continue;
                if (line.ends_with('\r')) line.pop_back();
                auto result = lookup(decode(std::string_view(line).substr(1)));
                if (!result.empty()) return result;
            }
        }
        for (const auto& dir : {project_ / "src", project_ / "include", sdk_ / "include"})
            if (auto result = lookup(dir); !result.empty()) return result;
        for (const auto& dir : system())
            if (auto result = lookup(dir); !result.empty()) return result;
        return {};
    }

  public:
    static Path resolve(const Path& from, IncludeDirective include) {
        return HeaderNavigation{}.find(from, decode(include.path), include.angled);
    }
    enum class Access { Denied, ReadOnly, Editable };
    static Access access(const Path& path) {
        const HeaderNavigation roots;
        auto canonical = roots.file(path);
        if (canonical.empty() || canonical != path) return Access::Denied;
        return roots.external(canonical) ? Access::ReadOnly : Access::Editable;
    }
};
}
