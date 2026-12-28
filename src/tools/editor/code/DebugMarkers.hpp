#pragma once

#include <filesystem>
#include <map>
#include <set>

namespace Editor {
struct DebugMarkers {
    using Path = std::filesystem::path;
    std::map<Path, std::set<int>> points;
    Path current;
    int line{};
    bool changed{};

    static bool supports(const Path& file) {
        const auto ext = file.extension();
        return ext == ".lua" || ext == ".cpp" || ext == ".hpp" || ext == ".h" ||
               ext == ".c" || ext == ".cc" || ext == ".cxx" || ext == ".inl";
    }
    void toggle(const Path& path, int number) {
        if (number < 1 || !supports(path)) return;
        auto& set = points[path];
        if (!set.erase(number)) set.insert(number);
        if (set.empty()) points.erase(path);
        changed = true;
    }
};
}
