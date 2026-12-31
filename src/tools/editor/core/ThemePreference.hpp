#pragma once

#include "EditorThemes.hpp"
#include <Alpha/Engine/SaveFile.hpp>
#include <Alpha/Engine/System.hpp>
#include <Alpha/Contracts/IO.hpp>

namespace Editor {
struct EditorScale {
    int percent;
    std::string_view name;
};
inline constexpr EditorScale editorScales[]{
    {0, "Auto"}, {75, "75%"}, {90, "90%"}, {100, "100%"}, {110, "110%"}, {125, "125%"},
    {150, "150%"}, {175, "175%"}, {200, "200%"}, {250, "250%"}, {300, "300%"}
};

class ThemePreference {
    std::filesystem::path file_;

    std::filesystem::path scaleFile() const { return file_.parent_path() / "scale"; }
    static bool validScale(int value) {
        for (auto choice : editorScales)
            if (choice.percent == value) return true;
        return false;
    }

  public:
    ThemePreference() {
        if (auto root = Alpha::Engine::userConfigDirectory())
            file_ = *root / "AlphaEngine" / "AlphaEditor" / "theme";
    }
    explicit ThemePreference(std::filesystem::path file) : file_(std::move(file)) {}

    int load() const {
        char id[40]{};
        if (Alpha::IO::InputFile(file_) >> id) {
            for (int i = 0; i < int(std::size(editorThemes)); ++i)
                if (editorThemes[i].id == id) return i;
        }
        return 0;
    }
    Alpha::Engine::Status save(const EditorTheme& theme) const {
        if (file_.empty()) return Alpha::Engine::fail("Cannot locate the user configuration directory");
        return Alpha::Engine::writeDocumentFile(file_, theme.id);
    }
    int loadScale() const {
        if (file_.empty()) return 0;
        Alpha::IO::InputFile input(scaleFile());
        int percent{};
        if (!(input >> percent) || !input.atEnd() || !validScale(percent)) return 0;
        return percent;
    }
    Alpha::Engine::Status saveScale(int percent) const {
        if (file_.empty()) return Alpha::Engine::fail("Cannot locate the user configuration directory");
        if (!validScale(percent)) return Alpha::Engine::fail("Unsupported editor scale");
        return Alpha::Engine::writeDocumentFile(scaleFile(), std::to_string(percent));
    }
};
}
