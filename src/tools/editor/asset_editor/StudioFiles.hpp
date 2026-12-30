#pragma once
#include "EditorProject.hpp"
#include "ProjectChanges.hpp"
#include <functional>
#include <set>

namespace Editor {
struct StudioFiles {
    using Path = std::filesystem::path;
    using Status = Alpha::Engine::Status;
    std::function<bool(const Path&)> modified;
    std::function<bool(const Path&)> inUse;
    std::set<Path> changes, localWrites;
    Path blocked;

    const ProjectFiles* provider{};
    const ProjectFiles& storage() const { return provider ? *provider : Editor::project.files(); }
    static const ProjectFiles& resolve(const StudioFiles* files) {
        return files ? files->storage() : Editor::project.files();
    }
    Status requireEdit(const Path& path) {
        if (path.empty()) return {};
        const auto access = storage().access(path);
        if (access.editable()) return {};
        blocked = path;
        return Alpha::Engine::fail("Cannot edit " + path.filename().string() + ". " +
                                   (access.message.empty() ? "Check Perforce access." : access.message));
    }

    Status check(const Path& path) const {
        if (modified && modified(path))
            return Alpha::Engine::fail("Save or discard unsaved changes to " + path.filename().string() + " first");
        return {};
    }
    Status checkReplacement(const Path& path) const {
        if (auto status = check(path); !status) return status;
        if (inUse && inUse(path))
            return Alpha::Engine::fail("Close the tool using " + path.filename().string() + " before replacing it");
        return {};
    }
    void written(const Path& path) {
        changes.insert(path);
        if (storage().drafted(path)) localWrites.insert(path);
    }
    Path nextDraft() {
        while (!localWrites.empty()) {
            auto first = localWrites.begin();
            if (storage().drafted(*first)) return *first;
            localWrites.erase(first);
        }
        return {};
    }
    Status commit(const Path& root, const std::vector<ProjectChange>& batch) {
        for (auto& change : batch) {
            if (auto s = check(change.path); !s) return s;
            if (change.kind == ProjectChange::Kind::Edit && change.before != change.after)
                if (auto s = requireEdit(change.path); !s) return s;
        }
        if (auto s = storage().commit(root, batch); !s) return s;
        for (auto& change : batch)
            written(change.path);
        return {};
    }
};
} // namespace Editor
