#pragma once
#include "StudioFiles.hpp"
#include "TextInput.hpp"
#include "Repository.hpp"
#include "FileActions.hpp"
#include <unordered_set>

namespace Editor::Vcs {
inline void retainSelection(std::unordered_set<std::string>& selected, const Snapshot& snapshot) {
    if (selected.empty()) return;
    std::unordered_set<std::string> retained;
    for (const auto& file : snapshot.changes)
        if (selected.contains(file.path)) retained.insert(file.path);
    selected.swap(retained);
}

struct PerforceSelection {
    bool reconcile{};
    std::string review;

    static PerforceSelection checked(const Snapshot& repo, const std::unordered_set<std::string>& files) {
        PerforceSelection result;
        if (files.empty() || repo.provider != Provider::Perforce) return result;
        const Change* first{};
        bool same = true;
        for (const auto& item : repo.changes) {
            if (!files.contains(item.path)) continue;
            if (!first) first = &item;
            same &= first->changelist == item.changelist;
            result.reconcile |= item.needsReconcile();
        }
        if (first && same && first->numbered()) result.review = first->changelist;
        return result;
    }
};

class VersionStudio {
    struct State;
    std::unique_ptr<State> state_;

  public:
    VersionStudio();
    ~VersionStudio();
    Status open(const std::filesystem::path& root, const std::filesystem::path& file, StudioFiles& files,
                FileIntent intent = {});
    bool active() const;
    bool writing() const;
    bool canRetarget() const;
    void poll();
    bool typing() const;
    void draw(Surface&, const std::vector<TextInput::Input>&, Window*, float, GameFrame&);
};
} // namespace Editor::Vcs
