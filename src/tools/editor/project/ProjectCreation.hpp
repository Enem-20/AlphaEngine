#pragma once

#include "ProjectBrowser.hpp"
#include <chrono>
#include <Alpha/Contracts/IO.hpp>
#ifdef __linux__
#include <cstdio>
#include <fcntl.h>
#endif

namespace Editor {
struct ProjectCreation {
    using Path = std::filesystem::path;
    using Status = Alpha::Engine::Status;
    enum class Template { Levels, Empty };

    static Status validate(std::string_view name) {
        using Alpha::Engine::fail;
        constexpr std::string_view letters = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz";
        if (name.empty() || !letters.contains(name.front()) || name.size() > 64 ||
            name.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz_0123456789") != name.npos)
            return fail("Use 1-64 letters, digits or _. Start with A-Z or a-z.");
        std::string lower(name);
        for (char& c : lower)
            if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
        for (auto reserved : {"all", "clean", "help", "install", "test", "package", "gamescripts",
                              "edit_cache", "rebuild_cache", "con", "prn", "aux", "nul"})
            if (lower == reserved) return fail("Reserved project name. Choose another name.");
        if (lower.size() == 4 && (lower.starts_with("com") || lower.starts_with("lpt")) &&
            lower.back() >= '1' && lower.back() <= '9')
            return fail("Reserved device name. Choose another name.");
        return {};
    }

    // Build in a private sibling. Never remove or merge the destination, even
    // when another launcher creates it while CMake is running.
    static Status publish(const Path& target, auto&& generate) {
        namespace fs = std::filesystem;
        using Alpha::Engine::fail;
        if (auto s = validate(ProjectBrowser::display(target.filename())); !s) return s;
        std::error_code ec;
        const auto parent = target.parent_path();
        if (!target.is_absolute() || !fs::is_directory(parent, ec))
            return fail("Select an existing parent folder.");
        if (ProjectBrowser::display(parent).find_first_of(";\r\n") != std::string::npos)
            return fail("Choose a parent folder without semicolons or line breaks.");
        auto available = [&] { return fs::symlink_status(target, ec).type() == fs::file_type::not_found; };
        if (!available()) return fail("Path already in use. Choose a new name.");
        const auto nonce = std::chrono::steady_clock::now().time_since_epoch().count();
        const auto staging = parent / (".alpha-new-" + std::to_string(nonce));
        if (!fs::create_directory(staging, ec))
            return fail("Cannot create a folder here. Check permissions.");
        auto stage = staging / target.filename();
        auto result = generate(stage);
        if (result && (!fs::is_directory(fs::symlink_status(stage, ec)) || !ProjectLocation::containsProject(stage) ||
                       !fs::is_regular_file(stage / "CMakeLists.txt", ec)))
            result = fail("Incomplete project. Check the installed SDK templates.");
        if (result) {
            bool published = false;
            if (available()) {
#ifdef __linux__
                published = ::renameat2(AT_FDCWD, stage.c_str(), AT_FDCWD, target.c_str(), RENAME_NOREPLACE) == 0;
#else
                fs::rename(stage, target, ec);
                published = !ec;
#endif
            }
            if (!published) result = fail("Cannot publish. Check the name and folder permissions.");
        }
        fs::remove_all(staging, ec);
        if (ec) Alpha::IO::err() << "Cannot remove temporary project directory " << staging << ": " << ec.message() << '\n';
        return result;
    }

    static Status create(const Path& target, Template layout, const Path& sdk) {
        const auto package = sdk / "lib/cmake/AlphaEngine";
        const auto script = package / "project/levels/tools/editor/project/NewProject.cmake";
        std::error_code ec;
        if (sdk.empty() || !std::filesystem::is_regular_file(script, ec))
            return Alpha::Engine::fail("Missing project templates. Reinstall the editor SDK.");
        return publish(target, [&](const Path& stage) -> Status {
            auto root = "-DAlphaEngine_DIR:PATH=" + ProjectBrowser::display(package);
            auto folder = "-DALPHA_PROJECT_DIR:PATH=" + ProjectBrowser::display(stage);
            auto generator = ProjectBrowser::display(script);
            const char* args[]{"cmake", root.c_str(), folder.c_str(),
                               layout == Template::Levels ? "-DALPHA_PROJECT_TEMPLATE=levels" :
                                                            "-DALPHA_PROJECT_TEMPLATE=empty",
                               "-P", generator.c_str()};
            if (auto result = Alpha::Engine::runProcess(args); !result) {
                Alpha::IO::err() << "Cannot generate project: " << result.error() << '\n';
                return Alpha::Engine::fail("Generation failed. Check CMake 3.28+ and SDK output.");
            }
            return {};
        });
    }
};
} // namespace Editor
