#pragma once
#include "ProjectFiles.hpp"
#include <filesystem>
#include <Alpha/Contracts/IO.hpp>
#include <string>
#include <string_view>

namespace Editor {
struct EditorProject {
    std::filesystem::path root, build, bin;
    std::string name, library, cmake, target, title;
    bool lua{true};
    std::string sdk;
    const ProjectFiles* storage{};
    const ProjectFiles& files() const { return storage ? *storage : workspaceFiles(); }
    bool readManifest() {
        auto manifest = build/"editor.project";
        Alpha::IO::InputFile input(manifest);
        if (!Alpha::IO::getline(input,name) || !Alpha::IO::getline(input,library) || !Alpha::IO::getline(input,cmake) ||
            name.empty() || library.empty() || std::filesystem::path(library).filename()!=library || cmake.empty()) return false;
        std::string flag;
        if (Alpha::IO::getline(input,flag)) lua = flag=="1";
        sdk.clear();
        Alpha::IO::getline(input,sdk);
        target = name+"Play";
        title = name+" - AlphaEditor";
        return true;
    }
};
inline EditorProject project;
}
