#pragma once

#include <Alpha/Engine/SaveFile.hpp>
#include <fstream>

namespace Editor {
struct DockPreference {
    std::string tab{"Console"}, view{"CPU"};
    bool hottest{};

    bool operator==(const DockPreference&) const = default;
    static bool valid(std::string_view tab) {
        return tab == "Console" || tab == "Output" || tab == "Terminal" || tab == "Profiler" || tab == "Debug" || tab == "History";
    }
    static DockPreference load(const std::filesystem::path& path) {
        char tab[32]{}, view[16]{};
        bool hottest{};
        if (!(std::ifstream(path) >> tab >> view >> hottest) || !valid(tab)) return {};
        return {tab, view, hottest};
    }
    Alpha::Engine::Status save(const std::filesystem::path& path) const {
        return Alpha::Engine::writeDocumentFile(path, tab + " " + view + (hottest ? " 1\n" : " 0\n"));
    }
};
}
