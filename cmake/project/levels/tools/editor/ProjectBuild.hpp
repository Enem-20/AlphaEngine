#pragma once
#include "EditorProject.hpp"
#include <iostream>
#include <SDL3/SDL.h>

namespace Editor {
class ProjectBuild {
    using Path = std::filesystem::path;
    EditorProject& project;
    static bool run(const char* const* args) {
        auto* process = SDL_CreateProcess(args,false);
        if (!process) return false;
        int code = -1;
        SDL_WaitProcess(process,true,&code);
        SDL_DestroyProcess(process);
        return code == 0;
    }
    static std::filesystem::path editorBuild() {
        namespace fs = std::filesystem;
        const fs::path init = "lib/cmake/AlphaEngine/EditorBuild.cmake";
        if (auto sdk = SDL_getenv("ALPHA_ENGINE_ROOT"); sdk && *sdk)
            return fs::path(sdk)/init;
        if (auto base = SDL_GetBasePath()) {
            auto prefix = (fs::path(base)/"..").lexically_normal();
            std::error_code ec;
            if (fs::is_regular_file(prefix/init,ec)) return prefix/init;
            return prefix/"install"/init;
        }
        return {};
    }
    static bool changed(const Path& path, std::filesystem::file_time_type stamp) {
        namespace fs = std::filesystem;
        std::error_code ec;
        if (!fs::exists(path,ec)) return bool(ec);
        if (fs::last_write_time(path,ec) > stamp || ec) return true;
        if (!fs::is_directory(path,ec)) return bool(ec);
        for (fs::recursive_directory_iterator it(path,ec), end; !ec && it!=end; it.increment(ec)) {
            if (it->last_write_time(ec) > stamp || ec) return true;
        }
        return bool(ec);
    }
    bool current(const Path& marker) const {
        namespace fs = std::filesystem;
        std::error_code ec;
        const auto stamp = fs::last_write_time(marker,ec);
        if (ec || !fs::is_regular_file(project.bin/project.library,ec) ||
            !fs::is_regular_file(project.build/"build.ninja",ec)) return false;
        for (auto input : {"CMakeLists.txt","game.features.cmake","limits.json","src","include","cmake","tools","assets"})
            if (changed(project.root/input,stamp)) return false;
        if (!project.sdk.empty()) {
            auto installed = Path(project.sdk)/"lib/cmake/AlphaEngine/sdk.stamp";
            if (fs::last_write_time(installed,ec) > stamp || ec) return false;
        }
        return !changed(project.build/"editor.project",stamp);
    }
    bool configure(const char* preset, const Path& init) const {
        namespace fs = std::filesystem;
        auto dir = project.root.string();
        std::error_code ec;
        if (!init.empty()) {
            if (!fs::is_regular_file(init,ec)) {
                std::cerr << "Missing editor SDK at " << init << ". Build the native editor workflow or set ALPHA_ENGINE_ROOT.\n";
                return false;
            }
            auto cache = init.string();
            auto out = project.build.string();
            const char* args[]{"cmake","--fresh","-S",dir.c_str(),"-B",out.c_str(),
                               "-G","Ninja","-C",cache.c_str(),nullptr};
            return run(args);
        }
        const char* args[]{"cmake","--fresh","-S",dir.c_str(),"--preset",preset,nullptr};
        return run(args);
    }

  public:
    explicit ProjectBuild(EditorProject& value) : project(value) {}
    bool open(int& argc, char** argv) {
        namespace fs = std::filesystem;
        std::error_code ec;
        int i = argc>1 && std::string_view(argv[1])=="--project" ? 2 : 1;
        auto path = i<argc && argv[i][0]!='-' ? argv[i] : nullptr;
        if (i==2 && !path) return false;
        auto& root = project.root;
        auto& build = project.build;
        root = fs::canonical(path ? path : ".",ec);
        if (ec || !fs::is_regular_file(root/"game.features.cmake",ec)) return false;
        if (path) {
            for (int j=1;j+i<=argc;++j) argv[j]=argv[j+i];
            argc-=i;
        }
#if defined(_WIN32)
        const char* preset = "windows-editor";
#elif defined(__APPLE__)
        const char* preset = "macos-editor";
#else
        const char* preset = "linux-editor";
#endif
        build = root/"build"/preset;
        project.bin = build/"bin";
        Path init;
        if (fs::exists(root/"cmake/ManagedToolchain.cmake",ec) &&
            !fs::exists(root/"external/preloaded/toolchain-manager/toolchains/Acquire.cmake",ec))
            init = editorBuild();
        const auto marker = build/"editor.ready";
        if (!project.readManifest() || !fs::is_regular_file(build/"CMakeCache.txt",ec) ||
            !fs::is_regular_file(project.cmake,ec) ||
            (!init.empty() && !fs::equivalent(init,Path(project.sdk)/"lib/cmake/AlphaEngine/EditorBuild.cmake",ec))) {
            if (!configure(preset,init) || !project.readManifest()) return false;
        } else if (current(marker)) return true;
        auto dir = build.string();
        const char* compile[]{project.cmake.c_str(),"--build",dir.c_str(),"--target",project.target.c_str(),nullptr};
        const auto started = fs::file_time_type::clock::now();
        if (!run(compile) || !project.readManifest() || !fs::is_regular_file(project.bin/project.library,ec))
            return false;
        if (std::ofstream{marker}) fs::last_write_time(marker,started,ec);
        return true;
    }
};
}
