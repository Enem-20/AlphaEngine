#pragma once
#include "EditorProject.hpp"

#include "Surface.hpp"
#include "WidgetFields.hpp"
#include "StyleDraft.hpp"
#include "SplineDraft.hpp"
#include <filesystem>
#include <utility>
#include <Alpha/Engine/SaveFile.hpp>

namespace Editor {

class Creator {
    using Path = std::filesystem::path;
    Path root_;
    struct Template {
        const char* title;
        const char* folder;
        const char* extension;
        const char* base;
    };
    static constexpr Template kinds[]{{"C++ Component", "src/components", ".hpp", "NewComponent"},
                                      {"Lua Script", "src/scripts/lua", ".lua", "NewScript"},
                                      {"UI Component", "src/ui", ".lua", "NewUI"},
                                      {"Slang Shader", "assets/shaders", ".slang", "NewShader"},
                                      {"Material", "assets/materials", ".mat", "NewMaterial"},
                                      {"Palette Texture", "assets/materials", ".material.json", "NewTexture"},
                                      {"Dialogue Graph", "assets/dialogues", ".json", "NewDialogue"},
                                      {"UI Style", "assets/ui/styles", ".style.json", "NewStyle"},
                                      {"3D Spline", "assets/splines", ".spline.json", "NewSpline"}};

  public:
    enum Kind { Component, Script, Screen, Shader, Material, Palette, Graph, Style, Spline } kind{};
    static inline const auto& widgets = WidgetFields::controls();
    unsigned widget{};
    bool active{};
    std::string name;
    explicit Creator(Path root = Editor::project.root) : root_(std::move(root)) {}
    Path path() const { return root_ / kinds[kind].folder / (name + kinds[kind].extension); }
    Path implementation() const { return path().replace_extension(".cpp"); }
    bool occupied() const {
        auto exists = [](const Path& file) {
            std::error_code ec;
            return std::filesystem::exists(std::filesystem::symlink_status(file, ec));
        };
        return exists(path()) || (kind == Component && exists(implementation()));
    }
    void choose(Kind type) {
        active = true;
        kind = type;
        name = kinds[kind].base;
        for (int i = 2; i < 10000 && occupied(); ++i)
            name = kinds[kind].base + std::to_string(i);
    }
    std::string source(unsigned slot = 0) const {
        switch (kind) {
        case Spline: return {}; // The scene is supplied by save().
        case Style:
            return StyleDraft::create(name);
        case Graph:
            return R"({
  "characters": [
    { "id": "speaker", "name": "Speaker" }
  ],
  "nodes": [
    {
      "id": "start",
      "characterId": "speaker",
      "nextId": null,
      "sentences": ["Hello."],
      "options": []
    }
  ]
}
)";
        case Component:
            return "#pragma once\n\nnamespace Gameplay::Components {\nstruct " + name +
                   " {\n    static const " + name + " defaults;\n    int value{defaults.value};\n};\n}\n";
        case Script:
            return "function Update(dt)\nend\n";
        case Screen: {
            const auto type = widgets[widget];
            std::string fields = "x=" + std::to_string(12 + (slot / 7) % 6 * 24) +
                                 ", y=" + std::to_string(12 + slot % 7 * 32) + ", ";
            if (WidgetFields::supports(type, "color") && !WidgetFields::supports(type, "text"))
                fields += "width=32, height=32, color=\"#77aaff\"";
            else {
                fields += "width=160, height=24";
                if (WidgetFields::supports(type, "value"))
                    fields += ", value=0.5";
                else if (WidgetFields::supports(type, "text"))
                    fields += ", text=\"" + name + "\"";
            }
            return "ui:mount(Canvas{\n    referenceWidth=320,\n    referenceHeight=240,\n    " +
                   std::string(type) + "{" + fields + "}\n})\n";
        }
        case Shader:
            return "#include \"AlphaEngine.slangh\"\n\nfloat4 shade(float2 uv, float4 tint) {\n    return "
                   "albedo.Sample(uv) * tint;\n}\n";
        case Material:
            return "{\n  \"r\": 1.0,\n  \"g\": 1.0,\n  \"b\": 1.0,\n  \"a\": 1.0,\n  \"filter\": \"linear\"\n}\n";
        case Palette:
            return "{\n  \"pixels\": [\"a\"],\n  \"palette\": {\"a\": \"#ffffff\"}\n}\n";
        }
        return {};
    }
    static Status create(const Path& file, const std::string& source) {
        namespace fs = std::filesystem;
        auto dir = Editor::project.root;
        std::error_code ec;
        auto rel = file.lexically_relative(dir);
        if (rel.empty() || rel != rel.lexically_normal() || *rel.begin() == "..")
            return fail("Invalid path");
        for (auto& part : rel.parent_path()) {
            dir /= part;
            if (fs::is_symlink(dir, ec))
                return fail("Cannot create through a symbolic link");
            fs::create_directory(dir, ec);
            if (ec)
                return fail(ec.message());
        }
        return Alpha::Engine::createDocumentFile(file, source);
    }
    Status save(unsigned slot = 0, std::string_view scene = {}, Vec3 center = {}) const {
        auto letter = [](char c) { return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z'); };
        if (name.empty() || !letter(name.front()) || !std::ranges::all_of(name, [&](char c) {
                return letter(c) || c == '_' || (c >= '0' && c <= '9');
            }))
            return fail("Use letters, digits and underscores, starting with a letter");
        if (kind == Spline) {
            auto text = SplineDraft::create(path().parent_path(), scene, center);
            if (!text) return fail(text.error());
            return create(path(), *text);
        }
        if (kind != Component) return create(path(), source(slot));
        if (occupied()) return fail("Component header or implementation already exists");
        const auto header = path();
        const auto declaration = source();
        const auto definition = "#include \"" + name + ".hpp\"\n\nnamespace Gameplay::Components {\n"
                                "constinit const " + name + " " + name + "::defaults{\n    .value = 0\n};\n}\n";
        if (auto status = create(header, declaration); !status) return status;
        auto status = create(implementation(), definition);
        if (!status) {
            std::error_code ec;
            if (Alpha::Engine::readDocumentFile(header) != declaration || !std::filesystem::remove(header, ec))
                return fail("Cannot create component implementation or roll back its header");
        }
        return status;
    }
    bool draw(Surface& ui, int x, int w, std::string& focus, auto&& field, bool selected, bool building) {
        ui.fill({x - 12, 40, w + 24, ui.height - 63}, Palette::panel);
        ui.text({x, 42, w - 80, 26}, "Create");
        if (ui.button({x + w - 70, 43, 70, 24}, "Cancel")) {
            active = false;
            focus.clear();
            return false;
        }
        for (unsigned i = 0; i < std::size(kinds); ++i) {
            bool enabled = Editor::project.lua || (i != Script && i != Screen);
            if (ui.button({x, 79 + int(i) * 30, w, 26}, kinds[i].title, i == kind, enabled)) {
                choose(Kind(i));
                focus.clear();
            }
        }
        constexpr int first = 89 + 30 * std::size(kinds);
        field(first, "File", name);
        ui.text({x, first + 31, w, 24}, path().lexically_relative(root_).generic_string(), Palette::muted);
        const bool attach = selected && kind <= Screen;
        int y = first + 64;
        if (kind == Component) {
            ui.text({x, first + 55, w, 24}, implementation().lexically_relative(root_).generic_string(), Palette::muted);
            y += 24;
        }
        if (kind == Screen) {
            for (unsigned i = 0; i < std::size(widgets); ++i)
                if (ui.button({x + int(i % 2) * (w / 2), y + int(i / 2) * 28, w / 2 - 2, 25}, widgets[i],
                              widget == i))
                    widget = i;
            y += 88;
        }
        return ui.button({x, y, w, 28}, attach ? "Create and attach" : kind == Component ? "Create files" : "Create file",
                         true, !building);
    }
};
}
