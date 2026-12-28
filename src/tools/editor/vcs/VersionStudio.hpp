#pragma once
#include "StudioFiles.hpp"
#include "TextInput.hpp"
#include "Repository.hpp"
#include <unordered_set>

namespace Editor::Vcs {
inline void retainSelection(std::unordered_set<std::string>& selected, const Snapshot& snapshot) {
    if (selected.empty()) return;
    std::unordered_set<std::string> retained;
    for (const auto& file : snapshot.changes)
        if (selected.contains(file.path)) retained.insert(file.path);
    selected.swap(retained);
}

class VersionStudio {
    struct State;
    std::unique_ptr<State> state_;

  public:
    VersionStudio();
    ~VersionStudio();
    Status open(const std::filesystem::path& root, const std::filesystem::path& file, StudioFiles& files);
    bool active() const;
    bool typing() const;
    void draw(Surface&, const std::vector<TextInput::Input>&, Window*, float, GameFrame&);
};
} // namespace Editor::Vcs
