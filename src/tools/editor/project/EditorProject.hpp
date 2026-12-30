#pragma once
#include "ProjectFiles.hpp"
#include <filesystem>
#include <fstream>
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
        std::ifstream input(manifest);
        if (!std::getline(input,name) || !std::getline(input,library) || !std::getline(input,cmake) ||
            name.empty() || library.empty() || std::filesystem::path(library).filename()!=library || cmake.empty()) return false;
        std::string flag;
        if (std::getline(input,flag)) lua = flag=="1";
        sdk.clear();
        std::getline(input,sdk);
        target = name+"Play";
        title = name+" - AlphaEditor";
        return true;
    }
};
inline EditorProject project;
}
