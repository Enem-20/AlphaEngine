#pragma once
#include "SourceFiles.hpp"
#include <Alpha/Engine/Authoring/EditorLayoutSource.hpp>
#include "PlayModules.hpp"

namespace Editor {
class EditorStyleSource {
    SourceFiles files_;
    bool compiledChanged_{true};
    std::string activeFile_;
    std::filesystem::path selected_;
public:
    static auto path() {
        auto directory = Editor::project.root / "editor";
        std::error_code ec;
        for (auto name : {"ui.lua", "ui.json", "ui.hpp"})
            if (std::filesystem::exists(directory / name, ec)) return directory / name;
        return directory / "ui.lua";
    }
    void reloadCompiled() { compiledChanged_ = true; }
    static auto initial() { return Editor::project.root / "tools/editor/Default.lua"; }
    static auto examplePath() { return Editor::project.root / "tools/editor/Inspector.lua"; }
    const std::string& filename() const { return activeFile_; }
    bool editing(const std::filesystem::path& file) const { return file == selected_; }

    std::optional<Status> refresh(const DraftSource auto& doc, bool example, PlayModules& modules, auto&& open) {
        std::error_code ec;
        auto file = example ? examplePath() : path();
        if (!example) selected_ = file;
        if (!example && !doc.draft(file) && !std::filesystem::exists(file, ec) && !ec)
            file = initial();
        bool compiled = file.extension() == ".hpp";
        if (!compiled) files_.add(file, doc);
        if (!files_.changed() && !(compiled && compiledChanged_))
            return std::nullopt;
        compiledChanged_ = false;
        activeFile_ = file.filename().string();

        auto loadLayout = [&](auto document) -> Status {
            if (!document) return fail(document.error());
            auto code = Alpha::Engine::Authoring::EditorLayoutSource::compile(*document);
            if (!code) return fail(code.error());
            return open(*code);
        };
        return compiled ? loadLayout(modules.editorLayout()) : files_.load(doc, [&](const auto& source) -> Status {
            if (file.extension() == ".json") return loadLayout(Alpha::Json::Codec{}.parse(source));
            return open(source);
        });
    }
};
}
