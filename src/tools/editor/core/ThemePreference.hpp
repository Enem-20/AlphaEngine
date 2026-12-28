#pragma once

#include "EditorThemes.hpp"
#include <Alpha/Engine/SaveFile.hpp>
#include <Alpha/Engine/System.hpp>
#include <fstream>

namespace Editor {
class ThemePreference {
    std::filesystem::path file_;

  public:
    ThemePreference() {
        if (auto root = Alpha::Engine::userConfigDirectory())
            file_ = *root / "AlphaEngine" / "AlphaEditor" / "theme";
    }
    explicit ThemePreference(std::filesystem::path file) : file_(std::move(file)) {}

    int load() const {
        char id[40]{};
        if (std::ifstream(file_) >> id) {
            for (int i = 0; i < int(std::size(editorThemes)); ++i)
                if (editorThemes[i].id == id) return i;
        }
        return 0;
    }
    Alpha::Engine::Status save(const EditorTheme& theme) const {
        if (file_.empty()) return Alpha::Engine::fail("Cannot locate the user configuration directory");
        return Alpha::Engine::writeDocumentFile(file_, theme.id);
    }
};
}
