#pragma once
#include "ProjectChanges.hpp"
#include <functional>
#include <set>

namespace Editor {
struct StudioFiles {
    using Path = std::filesystem::path;
    using Status = Alpha::Engine::Status;
    std::function<bool(const Path&)> modified;
    std::set<Path> changes;

    Status check(const Path& path) const {
        if (modified && modified(path))
            return Alpha::Engine::fail("Resolve the open text draft for " + path.filename().string() + " first");
        return {};
    }
    void written(const Path& path) { changes.insert(path); }
    Status commit(const Path& root, const std::vector<ProjectChange>& batch) {
        for (auto& change : batch)
            if (auto s = check(change.path); !s) return s;
        if (auto s = ProjectChanges::commit(root, batch); !s) return s;
        for (auto& change : batch)
            written(change.path);
        return {};
    }
};
} // namespace Editor
