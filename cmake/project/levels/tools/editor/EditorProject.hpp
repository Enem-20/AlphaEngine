#pragma once
#include <filesystem>
#include <fstream>
#include <string>
#include <iostream>
#include <SDL3/SDL.h>

namespace Editor {
struct EditorProject {
    std::filesystem::path root, build, bin;
    std::string name, library, cmake, target, title;
    bool lua{true};
    static bool run(const char* const* args) {
        auto* process = SDL_CreateProcess(args,false);
        if (!process) return false;
        int code = -1;
        SDL_WaitProcess(process,true,&code);
        SDL_DestroyProcess(process);
        return code == 0;
    }
    bool open(int& argc, char** argv) {
        namespace fs = std::filesystem;
        std::error_code ec;
        int i = argc>1 && std::string_view(argv[1])=="--project" ? 2 : 1;
        auto path = i<argc && argv[i][0]!='-' ? argv[i] : nullptr;
        if (i==2 && !path) return false;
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
        bin = build/"bin";
        auto manifest = build/"editor.project";
        if (!fs::exists(manifest,ec)) {
            auto dir = root.string();
            const char* configure[]{"cmake","-S",dir.c_str(),"--preset",preset,nullptr};
            if (!run(configure)) return false;
        }
        std::ifstream input(manifest);
        if (!std::getline(input,name) || !std::getline(input,library) || !std::getline(input,cmake) ||
            name.empty() || library.empty() || fs::path(library).filename()!=library || cmake.empty()) return false;
        std::string flag;
        if (std::getline(input,flag)) lua = flag=="1";
        target = name+"Play";
        title = name+" - AlphaEditor";
        auto dir = build.string();
        const char* compile[]{cmake.c_str(),"--build",dir.c_str(),"--target",target.c_str(),nullptr};
        return fs::is_regular_file(bin/library,ec) || run(compile);
    }
};
inline EditorProject project;
}
